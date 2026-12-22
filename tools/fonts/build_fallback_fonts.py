#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Build the bundled UI fonts from PT and Noto and the formula fonts from XITS."""

import argparse
import json
from io import BytesIO
from math import radians, tan
from pathlib import Path

from fontTools import subset
from fontTools.fontBuilder import buildCmapSubTable
from fontTools.misc.roundTools import otRound
from fontTools.pens.areaPen import AreaPen
from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.recordingPen import DecomposingRecordingPen, RecordingPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

FONTS = Path(__file__).resolve().parents[2] / 'app/resources/fonts'
XITS = FONTS.parents[2] / 'third_party/jkqtmathtext/lib/jkqtmathtext/resources/xits'
FONT_TIMESTAMP = 2082844800  # 1970-01-01 in the TrueType epoch.
# The value marks (edi ADR-0116 §8): a rounded square with the sign cut out, at private-use code
# points, drawn in the value's colour after its digits. A chain link for a shared value, a head
# and shoulders for a user constraint, a mirror for a value symmetry fixes or ties, a square root
# for one computed from other values. The outlines are in badge_icons.json: Font Awesome's, and
# edi's mirror.
BADGE_ICONS = Path(__file__).with_name('badge_icons.json')
BADGES = {0xE000: 'link', 0xE001: 'user', 0xE002: 'mirror', 0xE003: 'square-root'}
# The characters the UI faces keep: what edi's own text shows (Latin, Greek, digits, punctuation,
# super- and subscripts, arrows, the math, technical and crystallography symbols, the badges).
# Every face is in the web app's main file, so a script edi does not show is left out.
SHOWN = (
    (0x0000, 0x036F),  # Latin, IPA, modifier letters, combining marks
    (0x0370, 0x03FF),  # Greek
    (0x1D00, 0x1DFF),  # phonetic extensions: small capitals, modifier and subscript letters
    (0x1E00, 0x1EFF),  # Latin Extended Additional, such as the magnetic irreps' letters
    (0x2000, 0x20FF),  # punctuation, super- and subscripts, currency
    (0x2100, 0x24FF),  # letterlike, number forms, arrows, math operators, technical, enclosed
    (0x2500, 0x27FF),  # box drawing, geometric shapes, symbols, dingbats, math, arrows
    (0x2980, 0x2AFF),  # math symbols and operators
    (0x2C60, 0x2C7F),  # Latin Extended-C
    (0xE000, 0xE0FF),  # the badges
    (0xFB00, 0xFB06),  # ligatures
    (0x1D400, 0x1D7FF),  # mathematical letters, which the CIF dictionaries use
)


def rename(font: TTFont, family: str, style: str, *, noto_glyphs: bool = True) -> None:
    """Give each derivative a distinct family, full name and PostScript name."""
    postscript = f'{family.replace(" ", "")}-{style.replace(" ", "")}'
    names = {
        1: family,
        3: postscript,
        4: family if style == 'Regular' else f'{family} {style}',
        6: postscript,
        16: family,
        17: style,
    }
    if style in {'Light', 'ExtraLight'}:
        names[1] = names[16] = names[4]
        names[2] = 'Regular'
    for record in font['name'].names:
        if record.nameID in names:
            record.string = names[record.nameID]
        elif record.nameID == 0 and noto_glyphs:
            record.string = (
                record.toUnicode() + '\nPortions copyright 2022 The Noto Project Authors.'
            )


def donor_slant(font: TTFont, donor: TTFont) -> float:
    """Require the same weight and use the PT slant for upright mono-only symbols."""
    donor_name = donor['name'].getDebugName(6)
    if font['OS/2'].usWeightClass != donor['OS/2'].usWeightClass:
        raise ValueError(f'{donor_name} does not match the receiving weight')
    angle = font['post'].italicAngle
    if bool(angle) == bool(donor['post'].italicAngle):
        return 0
    if angle and donor_name.startswith('NotoSansMono-'):
        return tan(radians(-angle))
    raise ValueError(f'{donor_name} does not match the receiving style')


def append_glyphs(font: TTFont, donor: TTFont, cmap: dict[int, str]) -> None:
    """Add missing mappings and scaled outlines without importing donor hint programs."""
    donor_glyphs = donor.getGlyphSet()
    scale = font['head'].unitsPerEm / donor['head'].unitsPerEm
    slant = donor_slant(font, donor)
    transform = (scale, 0, scale * slant, scale, 0, 0)
    for code, source_name in sorted(donor.getBestCmap().items()):
        if code in cmap:
            continue
        name = f'fallback.u{code:04X}'
        outline = DecomposingRecordingPen(donor_glyphs)
        donor_glyphs[source_name].draw(outline)
        pen = TTGlyphPen(None)
        outline.replay(TransformPen(pen, transform))
        glyph = pen.glyph()
        font['glyf'][name] = glyph
        advance, bearing = donor['hmtx'][source_name]
        scaled_bearing = otRound(bearing * scale)
        if slant and glyph.numberOfContours > 0:
            glyph.recalcBounds(font['glyf'])
            scaled_bearing = glyph.xMin
        font['hmtx'][name] = otRound(advance * scale), scaled_bearing
        cmap[code] = name


def extend_cmap(font: TTFont, cmap: dict[int, str], added: dict[int, str]) -> None:
    """Extend the original BMP maps and add maps for supplementary characters."""
    full_maps = set()
    for subtable in font['cmap'].tables:
        if subtable.format == 12 and subtable.isUnicode():
            subtable.cmap.update(added)
            full_maps.add((subtable.platformID, subtable.platEncID))
        elif subtable.format == 4 and subtable.isUnicode():
            subtable.cmap.update((code, name) for code, name in added.items() if code < 0xFFFF)
    for platform, encoding in ((0, 4), (3, 10)):
        if (platform, encoding) not in full_maps:
            font['cmap'].tables.append(buildCmapSubTable(cmap, 12, platform, encoding))


def draw_square(pen: TransformPen, left: float, side: float, radius: float) -> None:
    """Draw the badge's rounded square clockwise, from its left edge."""
    right = left + side
    pen.moveTo((left, radius))
    pen.lineTo((left, side - radius))
    pen.qCurveTo((left, side), (left + radius, side))
    pen.lineTo((right - radius, side))
    pen.qCurveTo((right, side), (right, side - radius))
    pen.lineTo((right, radius))
    pen.qCurveTo((right, 0), (right - radius, 0))
    pen.lineTo((left + radius, 0))
    pen.qCurveTo((left, 0), (left, radius))
    pen.closePath()


def draw_icon(pen: TransformPen, icon: dict, left: float, side: float) -> None:
    """Draw the icon centred in the square at 60 % of its side, its outer contours as holes."""
    recorded = RecordingPen()
    recorded.value = [
        (op, tuple(tuple(point) for point in points)) for op, points in icon['outline']
    ]
    bounds = BoundsPen(None)
    recorded.replay(bounds)
    x_min, y_min, x_max, y_max = bounds.bounds
    scale = side * 0.6 / max(x_max - x_min, y_max - y_min)
    dx = left + side / 2 - scale * (x_min + x_max) / 2
    dy = side / 2 - scale * (y_min + y_max) / 2
    area = AreaPen()
    recorded.replay(area)
    recorded.replay(
        Cu2QuPen(
            TransformPen(pen, (scale, 0, 0, scale, dx, dy)),
            1.0,
            reverse_direction=area.value < 0,
        )
    )


def add_badges(font: TTFont, cmap: dict[int, str]) -> None:
    """Add the value marks, as tall as a capital and spaced like a digit."""
    icons = json.loads(BADGE_ICONS.read_text())
    _, bearing = font['hmtx'][cmap[ord('0')]]
    side = font['OS/2'].sCapHeight
    slant = tan(radians(-font['post'].italicAngle))
    for code, key in BADGES.items():
        if code in cmap:
            raise ValueError(f'U+{code:04X} is already mapped')
        pen = TTGlyphPen(None)
        slanted = TransformPen(pen, (1, 0, slant, 1, 0, 0))
        draw_square(slanted, bearing, side, round(side * 0.22))
        draw_icon(slanted, icons['glyphs'][key], bearing, side)
        glyph = pen.glyph()
        name = f'badge.{key}'
        font['glyf'][name] = glyph
        glyph.recalcBounds(font['glyf'])
        font['hmtx'][name] = otRound(side + 2 * bearing), glyph.xMin
        cmap[code] = name
    for record in font['name'].names:
        if record.nameID == 0:
            record.string = (
                record.toUnicode() + '\nValue badges after Font Awesome Free 5, SIL OFL 1.1.'
            )


def build_face(source: Path, family: str, style: str, donors: tuple[Path, ...]) -> bytes:
    """Build the face from the original PT data and the matching Noto donors."""
    font = TTFont(source, recalcTimestamp=False)
    original = font.getBestCmap()
    cmap = original.copy()
    for path in donors:
        with TTFont(path) as donor:
            append_glyphs(font, donor, cmap)
    if family == 'Edi Sans':
        add_badges(font, cmap)
    added = {code: cmap[code] for code in cmap.keys() - original.keys()}
    extend_cmap(font, cmap, added)
    rename(font, family, style)
    # The per-pixel advances in this table cover only the original PT glyph order.
    if 'hdmx' in font:
        del font['hdmx']
    options = subset.Options()
    options.layout_features = ['*']
    options.name_IDs = ['*']
    options.name_languages = ['*']
    options.notdef_outline = True
    options.recalc_timestamp = False
    shrink = subset.Subsetter(options)
    shrink.populate(unicodes=[code for first, last in SHOWN for code in range(first, last + 1)])
    shrink.subset(font)
    font['OS/2'].recalcUnicodeRanges(font)
    font['head'].created = FONT_TIMESTAMP
    font['head'].modified = FONT_TIMESTAMP
    output = BytesIO()
    font.save(output)
    return output.getvalue()


def faces() -> list[tuple[Path, str, str, tuple[Path, ...]]]:
    """Pair each PT face with the Noto files for its style."""
    result = []
    for style in ('Regular', 'Bold', 'Italic', 'Bold Italic'):
        filename = style.replace(' ', '')
        mono_style = 'Bold' if style.startswith('Bold') else 'Regular'
        result.append((
            FONTS / f'PT_Sans/PTSans-{filename}.ttf',
            'Edi Sans',
            style,
            (
                FONTS / f'Noto_Sans/NotoSans-{filename}.ttf',
                FONTS / f'Noto_Sans_Mono/NotoSansMono-{mono_style}.ttf',
            ),
        ))
    result.extend(
        (
            FONTS / f'Noto_Sans/NotoSans-{style}.ttf',
            'Edi Sans',
            style,
            (FONTS / f'Noto_Sans_Mono/NotoSansMono-{style}.ttf',),
        )
        for style in ('Light', 'ExtraLight')
    )
    result.append((
        FONTS / 'PT_Mono/PTMono-Regular.ttf',
        'Edi Mono',
        'Regular',
        (FONTS / 'Noto_Sans_Mono/NotoSansMono-Regular.ttf',),
    ))
    return result


def math_faces() -> list[tuple[Path, bytes]]:
    """Give each packaged XITS face a family that cannot match the upstream installation."""
    outputs = []
    for original in (
        'XITS-Bold',
        'XITS-BoldItalic',
        'XITS-Italic',
        'XITS-Regular',
        'XITSMath-Bold',
        'XITSMath-Regular',
    ):
        source = XITS / f'{original}.otf'
        group, _, variant = original.partition('-')
        family = 'Edi Formula Math' if group == 'XITSMath' else 'Edi Formula'
        style = variant.replace('BoldItalic', 'Bold Italic')
        font = TTFont(source, recalcTimestamp=False)
        rename(font, family, style, noto_glyphs=False)
        cff = font['CFF '].cff
        cff.fontNames[0] = font['name'].getDebugName(6)
        cff.topDictIndex[0].FamilyName = family
        cff.topDictIndex[0].FullName = font['name'].getDebugName(4)
        font['head'].created = FONT_TIMESTAMP
        font['head'].modified = FONT_TIMESTAMP
        output = BytesIO()
        font.save(output)
        outputs.append((
            source.with_name(f'{family.replace(" ", "")}-{variant}.otf'),
            output.getvalue(),
        ))
    return outputs


def text_faces() -> list[tuple[Path, bytes]]:
    """Build the UI text faces beside their original files."""
    return [
        (
            source.with_name(f'{family.replace(" ", "")}-{style.replace(" ", "")}.ttf'),
            build_face(source, family, style, donors),
        )
        for source, family, style, donors in faces()
    ]


def main() -> int:
    """Write or check each bundled face against the original and its donor outlines."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true', help='verify the committed fonts')
    args = parser.parse_args()
    failures = 0
    for output, data in (*text_faces(), *math_faces()):
        if args.check:
            if not output.is_file() or output.read_bytes() != data:
                print(f'{output.name}: differs from the face built from its sources')
                failures += 1
            else:
                print(f'{output.name}: matches its sources')
        else:
            output.write_bytes(data)
            print(f'Wrote {output.name}')
    return int(bool(failures))


if __name__ == '__main__':
    raise SystemExit(main())
