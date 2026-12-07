#!/usr/bin/env python3
"""Linked data reaches the cache and the readers through one path.

edi ADR-0130: ``edi::online::prepare_linked_data`` (core/src/linked_data.cpp) checks what the data
cache holds, fetches what is missing, keeps it and prepares it, for the app, the command line and
Python alike. A second route that serves a series, prepares a scan's folder or writes the cache
itself skips those checks, which is how a fit came to read a changed file. So the functions that do
those things are called only from the files that make up the path.

Run: ``python tools/checks/linked_data_owner.py`` (a lint step). Exit 0 when clean, 1 with one line
per call outside the path. ``--self-test`` checks the predicate on planted lines.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GATED = ('core', 'lib', 'app', 'cli')
SUFFIXES = {'.cpp', '.hpp', '.h', '.cc'}
# The path itself: where these functions are defined, and the one module that calls them.
OWNERS = {
    'core/src/linked_data.cpp',
    'core/src/online_link.cpp',
    'core/src/hdf5_blocks.cpp',
    'core/src/adapter.cpp',
    'core/include/edi/linked_data.hpp',
    'core/include/edi/online_link.hpp',
    'core/include/edi/hdf5_blocks.hpp',
    'core/include/edi/scan.hpp',
}
OWNED = (
    'serve_blocks',
    'prepare_scan',
    'prepare_files',
    'publish_file',
    'publish_staged',
    'staging_file',
    'block_copy',
    'enroll_blocks',
)
CALL = re.compile(r'\b(' + '|'.join(OWNED) + r')\s*\(')


def code_of(line: str) -> str:
    """The line without a trailing ``//`` comment, so prose naming a function is not a call."""
    at = line.find('//')
    return line if at < 0 else line[:at]


def calls(path: str, text: str) -> list[str]:
    """Each call of an owned function in ``text``, as ``path:line: text``; none for an owner."""
    if path in OWNERS:
        return []
    found = []
    for number, line in enumerate(text.splitlines(), 1):
        if CALL.search(code_of(line)):
            found.append(f'{path}:{number}: {line.strip()[:120]}')
    return found


def sites(root: Path) -> list[str]:
    found: list[str] = []
    for top in GATED:
        base = root / top
        if not base.is_dir():
            continue
        for path in sorted(base.rglob('*')):
            if not path.is_file() or path.suffix not in SUFFIXES:
                continue
            relative = path.relative_to(root).as_posix()
            found += calls(relative, path.read_text(encoding='utf-8', errors='replace'))
    return found


def self_test() -> int:
    planted = 'app/src/x.cpp'
    cases = [
        (planted, '    edi::online::publish_file(d, n, d, bytes);', 1),
        (planted, '    auto s = edi::nexus::serve_blocks (p, 1, 1, f);', 1),
        (planted, '    edi::prepare_scan(project, members, fetch);', 1),
        (planted, '    // prepare_scan( is named in a comment only', 0),
        (planted, '    edi::online::prepare_linked_data(project, files, t);', 0),
        ('core/src/linked_data.cpp', '    publish_file(d, n, d, bytes);', 0),
    ]
    failed = 0
    for path, line, expected in cases:
        if len(calls(path, line)) != expected:
            print(
                f'linked_data_owner self-test: {path}: {line!r} '
                f'gave {len(calls(path, line))}, not {expected}'
            )
            failed += 1
    return 1 if failed else 0


def main(argv: list[str]) -> int:
    if '--self-test' in argv:
        return self_test()
    found = sites(ROOT)
    for line in found:
        print(
            f'linked_data_owner: {line}: '
            'call it through edi::online::prepare_linked_data (ADR-0130)'
        )
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
