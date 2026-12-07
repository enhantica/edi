#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Build the bundled Edi Sans and Edi Mono faces from PT and Noto outlines."""

from pathlib import Path

from fontTools.fontBuilder import buildCmapSubTable
from fontTools.misc.roundTools import otRound
from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

FONTS = Path(__file__).resolve().parents[2] / 'app/resources/fonts'
NOTO_SANS = FONTS / 'Noto_Sans/NotoSans-Regular.ttf'
NOTO_MONO = FONTS / 'Noto_Sans_Mono/NotoSansMono-Regular.ttf'
FONT_TIMESTAMP = 2082844800  # 1970-01-01 in the TrueType epoch.


def rename(font: TTFont, family: str, style: str) -> None:
    """Give each derivative a distinct family, full name and PostScript name."""
    postscript = f'{family.replace(" ", "")}-{style}'
    names = {
        1: family,
        3: postscript,
        4: family if style == 'Regular' else f'{family} {style}',
        6: postscript,
        16: family,
        17: style,
    }
    for record in font['name'].names:
        if record.nameID in names:
            record.string = names[record.nameID]
        elif record.nameID == 0:
            record.string = (
                record.toUnicode() + '\nPortions copyright 2022 The Noto Project Authors.'
            )


def append_glyphs(font: TTFont, donor: TTFont, cmap: dict[int, str]) -> None:
    """Add missing mappings and scaled outlines without importing donor hint programs."""
    donor_glyphs = donor.getGlyphSet()
    scale = font['head'].unitsPerEm / donor['head'].unitsPerEm
    transform = (scale, 0, 0, scale, 0, 0)
    for code, source_name in sorted(donor.getBestCmap().items()):
        if code in cmap:
            continue
        name = f'fallback.u{code:04X}'
        outline = DecomposingRecordingPen(donor_glyphs)
        donor_glyphs[source_name].draw(outline)
        pen = TTGlyphPen(None)
        outline.replay(TransformPen(pen, transform))
        font['glyf'][name] = pen.glyph()
        advance, bearing = donor['hmtx'][source_name]
        font['hmtx'][name] = otRound(advance * scale), otRound(bearing * scale)
        cmap[code] = name


def extend_cmap(font: TTFont, cmap: dict[int, str], added: dict[int, str]) -> None:
    """Extend the original BMP maps and add maps for supplementary characters."""
    for subtable in font['cmap'].tables:
        if subtable.isUnicode():
            subtable.cmap.update((code, name) for code, name in added.items() if code < 0xFFFF)
    for platform, encoding in ((0, 4), (3, 10)):
        font['cmap'].tables.append(buildCmapSubTable(cmap, 12, platform, encoding))


def build_face(source: Path, family: str, style: str, donors: tuple[Path, ...]) -> set[int]:
    """Write a derived face and return the Unicode code points added to it."""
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
    output = source.with_name(f'{family.replace(" ", "")}-{style}.ttf')
    font.save(output)
    print(f'{output.name}: added {len(added)} code points')
    return set(added)


def main() -> None:
    """Build the four application faces beside their original files."""
    added = set()
    for style in ('Regular', 'Bold', 'Italic'):
        added.update(
            build_face(
                FONTS / f'PT_Sans/PTSans-{style}.ttf',
                'Edi Sans',
                style,
                (NOTO_SANS, NOTO_MONO),
            )
        )
    added.update(
        build_face(FONTS / 'PT_Mono/PTMono-Regular.ttf', 'Edi Mono', 'Regular', (NOTO_MONO,))
    )
    print(f'Added {len(added)} distinct code points')


if __name__ == '__main__':
    main()
