#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""A setting a view's toolbar controls has no second control in the sidebar (edi ADR-0017).

The structure view's toolbar and the pattern charts' toolbars switch settings in place; a sidebar
copy of the same switch came back twice after the owner removed it. This check collects every
setting a toolbar names (`options.<name>`, `Preferences.<name>`, `AppState.<name>`), in
StructureToolbar.qml and in each ChartToolbar or toolbar combo box block of app/qml, and refuses a
sidebar file (app/qml/Pages) that assigns one of them.

Usage: structure_controls.py               check the tree
       structure_controls.py --self-test   plants a sidebar copy of a toolbar switch to be refused
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
QML = ROOT / 'app/qml'
SIDEBAR = QML / 'Pages'
WHOLE_TOOLBARS = ('Components/StructureToolbar.qml',)
TOOLBAR_BLOCK = re.compile(r'\b(?:ChartToolbar|ToolbarComboBox|BoundedToolbarComboBox)\s*\{')
SETTING = re.compile(r'\b(?:options|Preferences|AppState)\.(\w+)')
ASSIGNED = re.compile(r'\b((?:options|Preferences|AppState)\.\w+)\s*=(?!=)')


def blocks(text: str) -> list[str]:
    """Each toolbar block of a file, from its opening brace to the matching one."""
    found = []
    for match in TOOLBAR_BLOCK.finditer(text):
        depth = 0
        for end in range(match.end() - 1, len(text)):
            depth += {'{': 1, '}': -1}.get(text[end], 0)
            if depth == 0:
                found.append(text[match.start() : end + 1])
                break
    return found


def key(name: str) -> str:
    owner, _, item = name.partition('.')
    return f'{owner}.{item}'


def toolbar_settings(files: dict[Path, str]) -> set[str]:
    settings = set()
    for path, text in files.items():
        whole = path.relative_to(QML).as_posix() in WHOLE_TOOLBARS
        for part in [text] if whole else blocks(text):
            settings |= {key(m.group(0)) for m in SETTING.finditer(part)}
    return settings


def problems(files: dict[Path, str]) -> list[str]:
    settings = toolbar_settings(files)
    found = []
    for path, text in sorted(files.items()):
        if SIDEBAR not in path.parents:
            continue
        outside = text
        for block in blocks(text):
            outside = outside.replace(block, '')
        for match in ASSIGNED.finditer(outside):
            if key(match.group(1)) in settings:
                line = text[: text.find(match.group(0))].count('\n') + 1
                where = f'{path.relative_to(ROOT)}:{line}'
                found.append(f'{where}: sets {match.group(1)}, which a view toolbar controls')
    return found


def tree() -> dict[Path, str]:
    return {path: path.read_text() for path in QML.rglob('*.qml')}


def self_test() -> int:
    files = tree()
    planted = SIDEBAR / 'Structure/PlantedCopy.qml'
    files[planted] = 'CheckBox {\n    onToggled: group.options.bonds = checked\n}\n'
    found = problems(files)
    if not any(line.startswith(str(planted.relative_to(ROOT))) for line in found):
        print(f'structure_controls self-test: a planted copy passed: {found}', file=sys.stderr)
        return 1
    print('structure_controls self-test: a sidebar copy of a toolbar switch is refused')
    return 0


def main() -> int:
    if sys.argv[1:] == ['--self-test']:
        return self_test()
    files = tree()
    found = problems(files)
    for line in found:
        print(line, file=sys.stderr)
    if not found:
        count = len(toolbar_settings(files))
        print(f'structure_controls: no sidebar control sets one of {count} toolbar settings')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
