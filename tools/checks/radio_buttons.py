#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Every radio button is the base's, with its one drawing of the circle (edi ADR-0017).

Every QML file but the base's own, app/qml/Base/Gui/Elements/RadioButton.qml, may use
EaElements.RadioButton or a type made from it, but not draw the circle itself: no `indicator` in
a radio button's block, no other control with the radio button's accessible role, no radio button
of Qt's own, and no round rectangle shown by `checked`.

Usage: radio_buttons.py               check the tree
       radio_buttons.py --self-test   plants a copy of each kind to be refused
"""

import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from display_glyphs import block, strip_comments

ROOT = Path(__file__).resolve().parents[2]
QML = ROOT / 'app/qml'
BASE = QML / 'Base/Gui/Elements/RadioButton.qml'
RADIO = re.compile(r'\b([\w.]*RadioButton)\s*\{')
ROUND = re.compile(r'\bRectangle\s*\{')
OWN = {'EaElements.RadioButton', 'ChoiceRadioButton'}


def own_lines(text: str) -> str:
    """The lines of a block that belong to its own object, not to the objects inside it."""
    depth, kept = 0, []
    for line in text.splitlines():
        if depth <= 1:
            kept.append(line)
        depth += line.count('{') - line.count('}')
    return '\n'.join(kept)


def problems(files: dict[str, str]) -> list[str]:
    found = []
    for name, raw in sorted(files.items()):
        text = strip_comments(raw)

        def add(at: int, what: str, name: str = name, text: str = text) -> None:
            found.append(
                f'{name}:{text.count(chr(10), 0, at) + 1}: {what}; use EaElements.RadioButton'
            )

        for match in RADIO.finditer(text):
            if match.group(1) not in OWN:
                add(match.start(), f'{match.group(1)} is not the shared radio button')
            own = own_lines(block(text, match.end() - 1))
            if re.search(r'^\s*indicator\s*:', own, re.MULTILINE):
                add(match.start(), 'a radio button draws its own indicator')
        for match in re.finditer(r'Accessible\.role\s*:\s*Accessible\.RadioButton', text):
            add(match.start(), 'another control acts as a radio button')
        for match in ROUND.finditer(text):
            own = own_lines(block(text, match.end() - 1))
            if re.search(r'radius\s*:\s*(?:width|height)\s*(?:/ 2|\* 0\.5)', own) and re.search(
                r'visible\s*:.*\bchecked\b', own
            ):
                add(match.start(), 'a hand-drawn radio dot')
    return found


def tree() -> dict[str, str]:
    return {
        path.relative_to(ROOT).as_posix(): path.read_text(encoding='utf-8')
        for path in QML.rglob('*.qml')
        if path != BASE
    }


PLANTED = {
    'indicator': 'EaElements.RadioButton {\n    indicator: Rectangle {\n    }\n}\n',
    'role': 'AbstractButton {\n    Accessible.role: Accessible.RadioButton\n}\n',
    'Qt': 'T.RadioButton {\n}\n',
    'dot': 'Item {\n    Rectangle {\n        radius: width / 2\n'
    '        visible: box.checked\n    }\n}\n',
}


def self_test() -> int:
    missed = [kind for kind, text in PLANTED.items() if len(problems({'planted.qml': text})) != 1]
    allowed = problems({'used.qml': 'EaElements.RadioButton {\n    text: "a"\n}\n'})
    if missed or allowed:
        print(f'radio_buttons self-test: missed {missed}, refused {allowed}', file=sys.stderr)
        return 1
    print('radio_buttons self-test: every planted copy is refused')
    return 0


def main() -> int:
    if '--self-test' in sys.argv[1:]:
        return self_test()
    found = problems(tree())
    for line in found:
        print(line, file=sys.stderr)
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
