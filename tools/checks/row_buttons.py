#!/usr/bin/env python3
"""A button in a table row draws no border and no background (the owner, 2026-12-08).

Every `...Button {` inside a TableRow or ListViewDelegate must set `background: Item {}`.
Buttons that draw no box of their own are allowed by name: the app's row-button components,
which are bare inside, radio buttons (a circle only) and plain AbstractButtons.
"""

import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from display_glyphs import block, strip_comments

ROOT = Path(__file__).resolve().parents[2]
BARE = {
    'LoadCellButton',
    'RowButtonCell',
    'AbstractButton',
    'T.AbstractButton',
    'EaElements.RadioButton',
}
ROW = re.compile(r'\b(?:TableRow|ListViewDelegate)\s*\{')
BUTTON = re.compile(r'\b([\w.]*Button)\s*\{')
NO_BACKGROUND = re.compile(r'^\s*background:\s*Item\s*\{\s*\}', re.MULTILINE)


def findings(root: Path = ROOT) -> list[str]:
    found = []
    for path in sorted((root / 'app/qml').rglob('*.qml')):
        text = strip_comments(path.read_text(encoding='utf-8'))
        rows = [(m.start(), m.start() + len(block(text, m.start()))) for m in ROW.finditer(text)]
        for match in BUTTON.finditer(text):
            if match[1] in BARE or not any(start < match.start() < end for start, end in rows):
                continue
            if NO_BACKGROUND.search(block(text, match.start())):
                continue
            line = text.count('\n', 0, match.start()) + 1
            found.append(
                f'{path.relative_to(root)}:{line}: a row button needs background: Item {{}}'
            )
    return found


def main() -> int:
    found = findings()
    for line in found:
        print(line, file=sys.stderr)
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
