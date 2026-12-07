"""Author glyph fingerprints directly from the pinned shared font, never from generated SVGs."""

import hashlib
import json
import re
from pathlib import Path

from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.ttLib import TTFont

from tests.fixtures.tutorial_cases.presentation import path_digest

ROOT = Path(__file__).resolve().parents[3]


def main():
    path = ROOT / 'website/surfaces/docs/assets/gui-icons/fontawesome-5-solid.otf'
    edi_path = ROOT / 'app/resources/fonts/Icons/ed-solid.ttf'
    stock, edi = TTFont(path), TTFont(edi_path)
    motif = json.loads((ROOT / 'tests/fixtures/icon_set/reference.json').read_text())
    if hashlib.sha256(edi_path.read_bytes()).hexdigest() != motif['sha256']['ed-solid.ttf']:
        raise ValueError(
            'Tutorial Edi glyphs must be captured from the independently pinned Motif font'
        )
    registry = json.loads((ROOT / 'app/examples/tags.json').read_text())['tags']

    def reference(font, name):
        glyph_set = font.getGlyphSet()
        pen = SVGPathPen(glyph_set)
        glyph_set[name].draw(TransformPen(pen, (1, 0, 0, -1, 0, font['hhea'].ascent)))
        return {
            'path_sha256': path_digest([pen.getCommands()]),
            'viewBox': [0, 0, font['hmtx'][name][0], font['head'].unitsPerEm],
        }

    glyphs = {}
    motif_glyphs = {}
    edi_map, stock_map = edi.getBestCmap(), stock.getBestCmap()
    for values in registry.values():
        for tag in values.values():
            icon = tag['icon']
            if icon.startswith('ed:'):
                codepoint = motif['glyphs'][icon.removeprefix('ed:')]
                motif_glyphs[icon] = reference(edi, edi_map[codepoint])
            elif tag['glyph']:
                codepoint = ord(tag['glyph'])
                glyphs[str(codepoint)] = reference(stock, stock_map[codepoint])
    toolbar = '\n'.join(
        (ROOT / 'app/qml/Components' / name).read_text()
        for name in ['ChartToolbar.qml', 'StructureToolbar.qml', 'SaveImageButton.qml']
    )
    toolbar_names = sorted(
        set(re.findall(r'"(ed:[a-z-]+)"', toolbar))
        | {'ed:structure', 'ed:magnetic-form-factors', 'ed:atom-sites'}
    )
    Path(__file__).with_name('glyphs.json').write_text(
        json.dumps(
            {
                'source': (
                    'EasyDiffraction Solid and Font Awesome Free Solid 5.15.4; '
                    'glyph outlines are the reference, not a regression capture'
                ),
                'font_sha256': hashlib.sha256(path.read_bytes()).hexdigest(),
                'glyphs': glyphs,
                'motif_glyphs': motif_glyphs,
                'toolbar': {
                    name: reference(edi, name.replace(':', '.')) for name in toolbar_names
                },
            },
            indent=2,
        )
        + '\n'
    )


if __name__ == '__main__':
    main()
