#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Merge the bundled Noto glyphs absent from each pinned PT face."""

from __future__ import annotations

import argparse
from pathlib import Path

from fontTools.misc.roundTools import otRound
from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont, getTableModule

RESOURCES = Path(__file__).resolve().parents[2] / 'app/resources/fonts'
FACES = (
    ('PT_Sans/PTSans-Regular.ttf', 'EasyDiffractionSans-Regular.ttf', 'Regular'),
    ('PT_Sans/PTSans-Bold.ttf', 'EasyDiffractionSans-Bold.ttf', 'Bold'),
    ('PT_Sans/PTSans-Italic.ttf', 'EasyDiffractionSans-Italic.ttf', 'Italic'),
    ('PT_Mono/PTMono-Regular.ttf', 'EasyDiffractionMono-Regular.ttf', 'Regular'),
)


def rename(font: TTFont, family: str, style: str, donors: list[TTFont]) -> None:
    name = font['name']
    full_name = family if style == 'Regular' else f'{family} {style}'
    postscript = f'{family.replace(" ", "")}-{style}'
    copyright_lines = [name.getDebugName(0), *(f['name'].getDebugName(0) for f in donors)]
    updates = {
        0: '\n'.join(dict.fromkeys(line for line in copyright_lines if line)),
        1: family,
        2: style,
        3: postscript,
        4: full_name,
        6: postscript,
        16: family,
        17: style,
        18: full_name,
        21: family,
        22: style,
    }
    for record in name.names[:]:
        if record.nameID in updates:
            name.setName(
                updates[record.nameID],
                record.nameID,
                record.platformID,
                record.platEncID,
                record.langID,
            )


def add_missing(font: TTFont, donors: list[TTFont], *, mono: bool) -> None:
    original = font.getBestCmap()
    mapped = dict(original)
    glyph_order = list(font.getGlyphOrder())
    mono_width = font['hmtx'].metrics[original[ord(' ')]][0]

    for donor in donors:
        if donor['head'].unitsPerEm != font['head'].unitsPerEm:
            raise ValueError('The pinned donor and primary fonts must have the same units per em')
        source = donor.getBestCmap()
        glyphs = donor.getGlyphSet()
        for code in sorted(source.keys() - mapped.keys()):
            source_name = source[code]
            width, left = donor['hmtx'].metrics[source_name]
            advance = mono_width if mono and width else width
            offset = otRound((advance - width) / 2)
            outline = DecomposingRecordingPen(glyphs)
            glyphs[source_name].draw(outline)
            pen = TTGlyphPen(None)
            outline.replay(TransformPen(pen, (1, 0, 0, 1, offset, 0)))

            name = f'edi_u{code:04X}'
            font['glyf'][name] = pen.glyph()
            font['hmtx'].metrics[name] = (advance, left + offset)
            glyph_order.append(name)
            mapped[code] = name

    font.setGlyphOrder(glyph_order)
    for subtable in font['cmap'].tables:
        if subtable.isUnicode() and subtable.format in {4, 12}:
            subtable.cmap.update(
                (code, name)
                for code, name in mapped.items()
                if subtable.format == 12 or code < 0xFFFF
            )
    if max(mapped) > 0xFFFF and not any(
        table.isUnicode() and table.format == 12 for table in font['cmap'].tables
    ):
        full = getTableModule('cmap').CmapSubtable.newSubtable(12)
        full.platformID, full.platEncID, full.language = 3, 10, 0
        full.cmap = mapped
        font['cmap'].tables.append(full)
    font['OS/2'].recalcUnicodeRanges(font)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        'base_fonts', type=Path, help='Fonts directory from the pinned gui-components'
    )
    parser.add_argument('output', type=Path, help='Output directory for the four derived fonts')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    noto_sans = TTFont(RESOURCES / 'Noto_Sans/NotoSans-Regular.ttf')
    noto_mono = TTFont(RESOURCES / 'Noto_Sans_Mono/NotoSansMono-Regular.ttf')
    for source, output, style in FACES:
        mono = source.startswith('PT_Mono/')
        family = 'EasyDiffraction Mono' if mono else 'EasyDiffraction Sans'
        donors = [noto_mono] if mono else [noto_sans, noto_mono]
        font = TTFont(args.base_fonts / source, recalcTimestamp=False)
        add_missing(font, donors, mono=mono)
        rename(font, family, style, donors)
        font.save(args.output / output)


if __name__ == '__main__':
    main()
