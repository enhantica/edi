#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""The length of the next release's notes, docs/release-notes/next.md (ADR-0072).

People read the notes in the app's update window: a line for each thing a user meets, not one for
each change of the code. So the file has

- at most 60 lines, blank lines and headings included;
- at most 160 characters in a note, counted as the release plan does: without its pull request
  link, tags and interfaces comment;
- the sections Added, Changed and Fixed only, under the headings the plan knows, each once, and
  no note above the first.

An empty file is fine: a release leaves it so. The form of a note is tools/release/plan.py's.

    python tools/checks/release_notes.py [--gate] [--self-test]

It only reports; with --gate it fails.
"""

from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/release'))

from note_sections import SECTION_HEADINGS, SECTION_NAMES  # noqa: E402
from plan import NOTE_LIMIT, note_text  # noqa: E402

NOTES = ROOT / 'docs/release-notes/next.md'
MOST_LINES = 60


def problems(text: str) -> list[str]:
    """What is too long or in a place of its own, a line each."""
    lines = text.splitlines()
    found = []
    if len(lines) > MOST_LINES:
        found.append(f'{len(lines)} lines, at most {MOST_LINES}')
    seen: list[str] = []
    for number, line in enumerate(lines, 1):
        if line.startswith('#'):
            name = SECTION_NAMES.get(line[3:]) if line.startswith('## ') else None
            if name is None:
                known = ', '.join(SECTION_HEADINGS.values())
                found.append(f'line {number}: heading {line!r}, only {known}')
            elif name in seen:
                found.append(f'line {number}: section {name} again')
            seen.append(name or line)
        elif line.startswith('- '):
            if not seen:
                found.append(f'line {number}: a note above the first section')
            length = len(note_text(line))
            if length > NOTE_LIMIT:
                found.append(f'line {number}: {length} characters, at most {NOTE_LIMIT}')
    return found


def self_test() -> None:
    """Each rule on a file that keeps it and on one that breaks it."""
    link = ' ([#7](https://github.com/enhantica/edi/pull/7))'
    tags = f'{link} `desktop` `web` <!-- interfaces: desktop,web -->'
    good = '\n\n'.join(
        f'## {heading}\n\n- {"a" * NOTE_LIMIT}{tags}' for heading in SECTION_HEADINGS.values()
    )
    known = 'only ' + ', '.join(SECTION_HEADINGS.values())
    cases = {
        '': [],
        good: [],
        good + '\n' * 50: [],
        good + '\n' * 51: ['61 lines, at most 60'],
        good.replace('- a', '- aa', 1): ['line 3: 161 characters, at most 160'],
        good + '\n## Not Fixed': [f"line 12: heading '## Not Fixed', {known}"],
        good + '\n### Fixed': [f"line 12: heading '### Fixed', {known}"],
        good + '\n## Fixed': ['line 12: section Fixed again'],
        '- a': ['line 1: a note above the first section'],
    }
    for text, expected in cases.items():
        if problems(text) != expected:
            raise SystemExit(f'self-test: {problems(text)} instead of {expected} for:\n{text}')


def main() -> int:
    """Report the problems of the notes file."""
    if '--self-test' in sys.argv[1:]:
        self_test()
        return 0
    found = problems(NOTES.read_text(encoding='utf-8'))
    for each in found:
        print(f'docs/release-notes/next.md: {each}')
    print(f'release notes: {len(found)} problem(s)')
    return 1 if found and '--gate' in sys.argv[1:] else 0


if __name__ == '__main__':
    raise SystemExit(main())
