# SPDX-License-Identifier: BSD-3-Clause
"""Prepare Zensical icons whose drawings come from the Edi webfonts."""

from __future__ import annotations

import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent
# Built in enhantica/motif and synced by tools/motif/sync.py.
ICONS = ROOT / 'icons.json'
STYLES = {'ed': 'ed-solid', 'ed-solid': 'ed-solid', 'ed-light': 'ed-light', 'ed-tech': 'ed-tech'}


def glyphs() -> dict[str, int]:
    """Read the fixed codepoints shared with the app."""
    return {
        name: row['codepoint']
        for name, row in json.loads(ICONS.read_text(encoding='utf-8')).items()
    }


def icon_svg(codepoint: int, style: str = 'ed-solid') -> str:
    """Give theme and diagrams the standard icon box backed by a font glyph."""
    return (
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" aria-hidden="true">'
        f'<text class="ed-font-glyph ed-icon {style}" x="0" y="21">&#{codepoint};</text></svg>'
    )


def write_icon_templates() -> None:
    """Expose the Edi names to the theme and to Markdown shortcodes."""
    icons = glyphs()
    root = ROOT / 'surfaces/overrides/.icons'
    for prefix, style in STYLES.items():
        folder = root / prefix
        folder.mkdir(parents=True, exist_ok=True)
        for name, codepoint in icons.items():
            (folder / f'{name}.svg').write_text(
                icon_svg(codepoint, style) + '\n', encoding='utf-8'
            )


if __name__ == '__main__':
    write_icon_templates()
