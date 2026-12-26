#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Refuse a web app whose main file or built-in fonts grew past their budgets.

    web_size.py [SITE]

The fonts are edi's own that cmake/EdiGuiBase.cmake packs into the app; their total is checked
always.
With SITE, the packed web app's folder, each edi_app.wasm in it is checked too: the release puts
the file in a Git repository, where GitHub refuses a file over 100 MiB.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RULES = ROOT / 'cmake/EdiGuiBase.cmake'
MAIN_FILE = 100 * 1024 * 1024
FONTS = 3_500_000
FONT = re.compile(r'"([^"]+\.(?:ttf|otf))"')


def font_files() -> list[Path]:
    """The font files of edi's own font resource (the base's two come with its fetched source)."""
    text = RULES.read_text(encoding='utf-8')
    own = text[text.index('"edi_fonts"') :]
    own = own[: own.index(')')]
    return [Path(name.replace('${PROJECT_SOURCE_DIR}', str(ROOT))) for name in FONT.findall(own)]


def problems(site: Path | None) -> list[str]:
    """Each budget passed, and each file the check cannot find."""
    found = []
    fonts = font_files()
    missing = [path for path in fonts if not path.is_file()]
    found += [f'{path.relative_to(ROOT)} is packed but missing' for path in missing]
    total = sum(path.stat().st_size for path in fonts if path.is_file())
    print(f'web-size: {len(fonts)} built-in fonts, {total} bytes (budget {FONTS})')
    if total > FONTS:
        found.append(f'the built-in fonts take {total} bytes, over the budget of {FONTS}')
    if site is not None:
        mains = sorted(site.glob('*/edi_app.wasm'))
        if not mains:
            found.append(f'{site} holds no */edi_app.wasm')
        for main in mains:
            size = main.stat().st_size
            print(f'web-size: {main.relative_to(site)} {size} bytes (budget {MAIN_FILE})')
            if size > MAIN_FILE:
                found.append(f'{main.name} takes {size} bytes, over the budget of {MAIN_FILE}')
    return found


def main(argv: list[str]) -> int:
    if len(argv) > 1:
        print(__doc__, file=sys.stderr)
        return 2
    found = problems(Path(argv[0]) if argv else None)
    for line in found:
        print(f'web-size: {line}', file=sys.stderr)
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
