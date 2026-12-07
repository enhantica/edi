#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Build the bundled Edi Sans and Edi Mono faces from PT and Noto outlines."""

import argparse
from io import BytesIO
from math import radians, tan
from pathlib import Path

from fontTools.fontBuilder import buildCmapSubTable
from fontTools.misc.roundTools import otRound
from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

FONTS = Path(__file__).resolve().parents[2] / 'app/resources/fonts'
FONT_TIMESTAMP = 2082844800  # 1970-01-01 in the TrueType epoch.


def rename(font: TTFont, family: str, style: str) -> None:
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
        names[1] = names[4]
        names[2] = 'Regular'
    for record in font['name'].names:
        if record.nameID in names:
            record.string = names[record.nameID]
        elif record.nameID == 0:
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


def build_face(source: Path, family: str, style: str, donors: tuple[Path, ...]) -> bytes:
    """Build the face from the original PT data and the matching Noto donors."""
    font = TTFont(source, recalcTimestamp=False)
    original = font.getBestCmap()
    cmap = original.copy()
    for path in donors:
        with TTFont(path) as donor:
            append_glyphs(font, donor, cmap)
    added = {code: cmap[code] for code in cmap.keys() - original.keys()}
    extend_cmap(font, cmap, added)
    rename(font, family, style)
    # The per-pixel advances in this table cover only the original PT glyph order.
    if 'hdmx' in font:
        del font['hdmx']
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


def main() -> int:
    """Write or check each bundled face against the original and its donor outlines."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true', help='verify the committed fonts')
    args = parser.parse_args()
    failures = 0
    for source, family, style, donors in faces():
        output = source.with_name(f'{family.replace(" ", "")}-{style.replace(" ", "")}.ttf')
        data = build_face(source, family, style, donors)
        if args.check:
            if not output.is_file() or output.read_bytes() != data:
                print(f'{output.name}: differs from the face built from its styled donors')
                failures += 1
            else:
                print(f'{output.name}: matches its styled donors')
        else:
            output.write_bytes(data)
            print(f'Wrote {output.name}')
    return int(bool(failures))


if __name__ == '__main__':
    raise SystemExit(main())
