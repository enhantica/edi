#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Write the app's Tutorials list: the three tours, then the learning path's lessons (ADR-0119).

The tour entries are declared here and their cards come from tools/docs/interface_tours.py.
The lessons follow in their sections' order, each from its record (tools/docs/lesson_pages.py).
The old case tutorial pages redirect to the lessons in docs/user/lessons/case-successors.yml.

    python tools/docs/app_builtin_tutorials.py          # write app/tutorials/manifest.json
    python tools/docs/app_builtin_tutorials.py --check  # refuse a manifest that differs
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/docs'))

import interface_tours  # noqa: E402
import lesson_pages  # noqa: E402

MANIFEST = ROOT / 'app/tutorials/manifest.json'
# The app's tour roster in display order, independent of the manifest this tool checks.
BUILT_INS = (
    (
        'interface',
        'Getting around',
        'Find the workflow tabs, the sidebar, the main area and the status bar',
        'tour.json',
        True,
    ),
    (
        'tour-sidebar',
        'Sidebar in depth',
        'Find the Info, Text, Tools and Settings tabs of every page',
        'tour-sidebar.json',
        True,
    ),
    (
        'tour-preferences',
        'Preferences and the assistant',
        'Set preferences and tooltips, and find the assistant and help',
        'tour-preferences.json',
        False,
    ),
)


def build() -> dict:
    """The manifest: the tours, then every lesson offered in the app."""
    sections, records = lesson_pages.load()
    expected = [
        f'lesson-{lesson}'
        for section in sections
        for lesson in map(str, section['lessons'])
        if 'app' in records[lesson]['interfaces']
    ]
    lessons = lesson_pages.builtin_entries()
    actual = [entry['id'] for entry in lessons]
    if actual != expected:
        missing = ', '.join(sorted(set(expected) - set(actual))) or 'none'
        extra = ', '.join(sorted(set(actual) - set(expected))) or 'none'
        raise lesson_pages.RecordError(
            f'App lesson entries differ from the declared interfaces (missing: {missing}, '
            f'extra: {extra})'
        )

    minutes = lesson_pages.minutes_by_id()
    tours = [
        {
            'id': key,
            'title': title,
            'description': description,
            'project': 'temporary' if uses_project else 'none',
            'start': 'example:pd-neut-cwl_lbco-hrpt' if uses_project else 'none',
            'completion': ['keep', 'discard'] if uses_project else [],
            'stop': 'restore-user-project' if uses_project else '',
            'tour': filename,
            'tags': ['tutorial:Tour', *lesson_pages.time_tag(minutes.get(key))],
        }
        for key, title, description, filename, uses_project in BUILT_INS
    ]
    return {'schema': 1, 'tutorials': tours + lessons}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    try:
        text = json.dumps(build(), indent=2, ensure_ascii=False) + '\n'
    except lesson_pages.RecordError as error:
        print(f'app_builtin_tutorials: {error}', file=sys.stderr)
        return 1
    if args.check:
        if not MANIFEST.is_file() or MANIFEST.read_text(encoding='utf-8') != text:
            print('app/tutorials/manifest.json differs from the tours and lessons; run me')
            return 1
        _, records = lesson_pages.load()
        problems = lesson_pages.check_builtins(records)
        for problem in problems:
            print(f'app_builtin_tutorials: {problem}', file=sys.stderr)
        if interface_tours.main(['--check']) or problems:
            return 1
        print('built-in tutorials match the tours and lessons')
        return 0
    MANIFEST.write_text(text, encoding='utf-8')
    print(f'wrote {MANIFEST.relative_to(ROOT)}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
