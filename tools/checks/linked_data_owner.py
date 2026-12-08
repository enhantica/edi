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
# The path itself: each file that defines or calls these functions, and the ones it may name.
# A name outside its file's list is a route around the path, as a call from any other file is.
OWNERS = {
    'core/src/linked_data.cpp': {
        'block_copy',
        'enroll_blocks',
        'prepare_files',
        'prepare_scan',
        'publish_file',
        'publish_staged',
        'fetch_remaining',
        'serve_blocks',
        'staging_file',
    },
    'core/src/online_link.cpp': {
        'block_copy',
        'enroll_blocks',
        'prepare_files',
        'publish_file',
        'publish_staged',
        'staging_file',
    },
    'core/include/edi/online_link.hpp': {
        'block_copy',
        'enroll_blocks',
        'prepare_files',
        'publish_file',
        'publish_staged',
        'staging_file',
    },
    'core/src/hdf5_blocks.cpp': {'serve_blocks', 'fetch_remaining'},
    'core/include/edi/hdf5_blocks.hpp': {'serve_blocks', 'fetch_remaining'},
    'core/src/adapter.cpp': {'prepare_scan', 'prepare_files'},
    'core/include/edi/scan.hpp': {'prepare_scan'},
}
OWNED = (
    'fetch_remaining',
    'serve_blocks',
    'prepare_scan',
    'prepare_files',
    'publish_file',
    'publish_staged',
    'staging_file',
    'block_copy',
    'enroll_blocks',
)
# The name itself, not only a call: a reference to the function is a route as much as a call,
# and a call whose parenthesis is on the next line is still a call.
NAME = re.compile(r'\b(' + '|'.join(OWNED) + r')\b')
PROSE = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"', re.DOTALL)


def code_of(text: str) -> str:
    """The text without comments and string literals, line breaks kept: prose is no call."""
    return PROSE.sub(lambda m: '\n' * m.group(0).count('\n'), text)


def calls(path: str, text: str) -> list[str]:
    """Each use of an owned function ``path`` may not make, as ``path:line: text``."""
    allowed = OWNERS.get(path, set())
    lines = text.splitlines()
    found = []
    for number, line in enumerate(code_of(text).splitlines(), 1):
        if any(name not in allowed for name in NAME.findall(line)):
            found.append(f'{path}:{number}: {lines[number - 1].strip()[:120]}')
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
        (planted, '    auto prepare = &edi::prepare_scan;', 1),
        (planted, '    run(edi::online::prepare_files);', 1),
        (planted, '    edi::online::publish_staged\n        (d, n, s, staged);', 1),
        (planted, '    // prepare_scan( is named in a comment only', 0),
        (planted, '    /* block_copy(d, n, 1);\n       staging_file(d, n); */ int x = 0;', 0),
        (planted, '    log("prepare_scan(project) failed");', 0),
        (planted, '    edi::online::prepare_linked_data(project, files, t);', 0),
        ('core/src/linked_data.cpp', '    publish_file(d, n, d, bytes);', 0),
        ('core/src/adapter.cpp', '    prepare_files(link, members, fetch);', 0),
        ('core/src/adapter.cpp', '    edi::online::publish_file(d, n, d, bytes);', 1),
        ('core/src/hdf5_blocks.cpp', '    auto c = block_copy(d, n, 1);', 1),
    ]
    failed = 0
    for path, text, expected in cases:
        if len(calls(path, text)) != expected:
            print(
                f'linked_data_owner self-test: {path}: {text!r} '
                f'gave {len(calls(path, text))}, not {expected}'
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
