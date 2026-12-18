# SPDX-License-Identifier: BSD-3-Clause
"""Refuse a bundled assistant skill that names an app element the app no longer has.

A skill names the elements it acts on as ``ui:<id>``; each id must be an element's id in the
app's QML or sources, so a renamed or removed control fails here instead of at a user's click.
"""

import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from load_menus import line_names

ROOT = Path(__file__).resolve().parents[2]
SKILLS = ROOT / 'data/assistant/skills'
APP = [*sorted((ROOT / 'app/qml').rglob('*.qml')), *sorted((ROOT / 'app/src').rglob('*.cpp'))]
NAMED = re.compile(r'`ui:([A-Za-z0-9_.-]+)`')


def main() -> int:
    app = '\n'.join(path.read_text(encoding='utf-8') for path in APP)
    built = line_names(ROOT)  # the load menus' lines, whose names are put together in the app
    missing = [
        f'{skill.relative_to(ROOT)}: ui:{element}'
        for skill in sorted(SKILLS.rglob('*.md'))
        for element in sorted(set(NAMED.findall(skill.read_text(encoding='utf-8'))))
        if element not in built and f'"{element}"' not in app and f"'{element}'" not in app
    ]
    for line in missing:
        print(f'skill-ui-ids: no app element is named {line}', file=sys.stderr)
    if not missing:
        print('skill-ui-ids: every element a skill names is in the app')
    return 1 if missing else 0


if __name__ == '__main__':
    sys.exit(main())
