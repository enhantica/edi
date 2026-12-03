#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Build the three application TTFs and the matching documentation WOFF2s."""

from __future__ import annotations

import argparse
import io
import json
import re
from pathlib import Path
from typing import TYPE_CHECKING

import pathops
from defusedxml import ElementTree
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.svgLib.path import parse_path
from picosvg.svg import SVG

if TYPE_CHECKING:
    from fontTools.ttLib import TTFont
    from fontTools.ttLib.tables._g_l_y_f import Glyph

ROOT = Path(__file__).resolve().parents[2]
ARTWORK = ROOT / 'icons'
APP = ROOT / 'app/resources/fonts/Icons'
WEB = ROOT / 'website/surfaces/docs/assets/gui-icons'
STYLE = ROOT / 'app/qml/Base/Gui/Style'
FAMILIES = {
    'ed-solid': 'ED Icons Solid',
    'ed-light': 'ED Icons Light',
    'ed-tech': 'ED Icons Technical',
}
UNITS = 1024
ASCENT = 896
ROCKET_SPAN = 812  # Visible size of the approved Start glyph, in font units.
DESCENT = ASCENT - UNITS
SVG_TAG = '{http://www.w3.org/2000/svg}'
TOKEN = re.compile(r'[a-z0-9]+(?:-[a-z0-9]+)*')


def outline(file: Path) -> Glyph:
    """Expand a monochrome SVG into a TrueType outline, including stroke and clip geometry."""
    root = ElementTree.fromstring(file.read_text(encoding='utf-8'))
    for child in list(root):
        if child.tag in {SVG_TAG + 'title', SVG_TAG + 'desc'}:
            root.remove(child)
    source = (
        ElementTree
        .tostring(root, encoding='unicode')
        .replace('xmlns:ns0=', 'xmlns=')
        .replace('ns0:', '')
    )
    pico = SVG.fromstring(source.replace('currentColor', 'black')).topicosvg(ndigits=4)
    view = pico.view_box()
    if view is None or min(view.w, view.h) <= 0:
        raise ValueError(f'{file}: expected a positive SVG viewBox')
    combined = None
    for shape in pico.shapes():
        # A monochrome font keeps the spinner's foreground arc and drops its faint track.
        if shape.fill == 'none' or shape.opacity * shape.fill_opacity < 0.5:
            continue
        path = pathops.Path()
        path.fillType = (
            pathops.FillType.EVEN_ODD if shape.fill_rule == 'evenodd' else pathops.FillType.WINDING
        )
        parse_path(shape.d, path.getPen())
        path.simplify(fix_winding=True)
        combined = path if combined is None else pathops.op(combined, path, pathops.PathOp.UNION)
    if combined is None or not len(combined):
        raise ValueError(f'{file}: the font has no visible outline')
    pen = TTGlyphPen(None)
    quadratic = Cu2QuPen(pen, 0.75, reverse_direction=True)
    combined.draw(TransformPen(quadratic, centered_transform(combined.bounds, file)))
    return pen.glyph()


def centered_transform(bounds: tuple[float, float, float, float], file: Path) -> tuple[float, ...]:
    """Place the visible outline in the same optical space as the Start rocket."""
    left, top, right, bottom = bounds
    long_side = max(right - left, bottom - top)
    short_side = min(right - left, bottom - top)
    if short_side <= 0:
        raise ValueError(f'{file}: the font has a degenerate outline')
    # Wide and tall icons can extend a little farther to balance their smaller footprint.
    span = ROCKET_SPAN * (1 + 0.1 * (1 - short_side / long_side))
    scale = span / long_side
    dx = (UNITS - (left + right) * scale) / 2
    dy = ASCENT - (UNITS - (top + bottom) * scale) / 2
    return scale, 0, 0, -scale, dx, dy


def read_mapping() -> dict:
    data = json.loads((ARTWORK / 'glyphs.json').read_text(encoding='utf-8'))
    names = data['icons']
    if any(not TOKEN.fullmatch(name) for name in names):
        raise ValueError(
            'Icon names must contain lowercase ASCII letters, numbers and single hyphens'
        )
    occupied = {entry['codepoint'] for entry in names.values()}
    if len(occupied) != len(names) or not all(0xE000 <= code <= 0xF8FF for code in occupied):
        raise ValueError('Each custom icon must have a unique private-use codepoint')
    for name, entry in names.items():
        target = entry.get('same_as')
        if target is not None and (target not in names or names[target].get('same_as')):
            raise ValueError(f'{name}: shared artwork must point directly to a source icon')
    return data


def build_font(key: str, family: str, data: dict) -> TTFont:
    """Build the same glyph repertoire in each style, with matching layout metrics."""
    icons = data['icons']
    expected = {f'{name}.svg' for name, entry in icons.items() if 'same_as' not in entry}
    actual = {file.name for file in (ARTWORK / key).glob('*.svg')}
    if actual != expected:
        raise ValueError(f'{key}: SVG names and glyph map differ: {sorted(actual ^ expected)}')

    glyphs = {'.notdef': TTGlyphPen(None).glyph()}
    cmap = {}
    for name, entry in sorted(icons.items(), key=lambda item: item[1]['codepoint']):
        target = entry.get('same_as', name)
        glyph = f'ed.{target}'
        if target == name:
            glyphs[glyph] = outline(ARTWORK / key / f'{name}.svg')
        cmap[entry['codepoint']] = glyph
    builder = FontBuilder(UNITS, isTTF=True)
    builder.setupGlyphOrder(list(glyphs))
    builder.setupCharacterMap(cmap)
    builder.setupGlyf(glyphs)
    builder.setupHorizontalMetrics({
        name: (UNITS, getattr(glyph, 'xMin', 0)) for name, glyph in glyphs.items()
    })
    builder.setupHorizontalHeader(ascent=ASCENT, descent=DESCENT, lineGap=0)
    builder.setupNameTable({
        'familyName': family,
        'styleName': 'Regular',
        'uniqueFontIdentifier': f'EasyDiffraction:{family}',
        'fullName': family,
        'psName': family.replace(' ', ''),
        'copyright': 'EasyDiffraction. See icons/artwork-sources.json and icons/licenses.',
        'version': 'Version 1.0',
    })
    builder.setupOS2(
        sTypoAscender=ASCENT,
        sTypoDescender=DESCENT,
        usWinAscent=ASCENT,
        usWinDescent=-DESCENT,
        usWeightClass=400,
    )
    builder.setupPost()
    font = builder.font
    font.recalcTimestamp = False
    font['head'].created = font['head'].modified = 2082844800
    return font


def font_bytes(font: TTFont, flavor: str | None) -> bytes:
    """Serialize a desktop or web font without changing its glyphs."""
    font.flavor = flavor
    target = io.BytesIO()
    font.save(target)
    return target.getvalue()


def resolver(data: dict) -> bytes:
    """Expose the stable name and codepoint maps to the QML resolver."""
    arrays = {
        'edi': {k: v['codepoint'] for k, v in data['icons'].items()},
        'faSolid': data['fa_solid'],
        'faRegular': data['fa_regular'],
        'faFromEdi': {k: v['fa'] for k, v in data['icons'].items() if v['fa']},
    }
    text = [
        '// SPDX-License-Identifier: BSD-3-Clause',
        '// Generated by tools/icons/build.py.',
        '.pragma library',
        '',
    ]
    for name, values in arrays.items():
        text.append(f'var {name} = {json.dumps(values, sort_keys=True, indent=4)};')
    return ('\n'.join(text) + '\n').encode()


def main() -> None:
    """Regenerate the checked-in assets or verify a rebuild is identical."""
    command = argparse.ArgumentParser(description=__doc__)
    command.add_argument(
        '--check', action='store_true', help='Fail if rebuilding would change a generated file.'
    )
    args = command.parse_args()
    data = read_mapping()
    outputs = {STYLE / 'IconGlyphs.js': resolver(data)}
    for key, name in FAMILIES.items():
        font = build_font(key, name, data)
        outputs[APP / f'{key}.ttf'] = font_bytes(font, None)
        outputs[WEB / f'{key}.woff2'] = font_bytes(font, 'woff2')
    stale = []
    for path, content in outputs.items():
        if path.is_file() and path.read_bytes() == content:
            continue
        if args.check:
            stale.append(str(path.relative_to(ROOT)))
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content)
    if stale:
        command.exit(1, 'Rebuild the icon assets: ' + ', '.join(stale) + '\n')
    print(f'{len(FAMILIES)} icon families with {len(data["icons"])} named icons each.')


if __name__ == '__main__':
    main()
