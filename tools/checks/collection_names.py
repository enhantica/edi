#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Check that the example collection holds every entry asked for, in formats users can open.

The app, lessons and tutorials ask for its entries, and installed apps read it too: no file may be
in a format the last released edi refuses (``build_collection.newer_formats``).

The collection's files and names come from this checkout (``tools/data/build_collection.py``,
edi ADR-0068), so an example that is renamed, split or joined renames its entries. This check
writes the collection into a temporary folder and compares its names. It cannot see whether that
collection has been published, and it reads only names written out in the forms of ``ASKED``: not
``download:`` checks, names put together or kept in variables, linked scans saved in a project, or
an entry of another kind under the same name.
"""

from __future__ import annotations

import contextlib
import io
import re
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'data'))
import build_collection

ROOT = Path(__file__).resolve().parents[2]

# How each kind of file names an entry.
ASKED = [
    re.compile(r"""download_data\(\s*\\?['"]([^'"\\<]+)"""),
    re.compile(r'\bdownload-data ([a-z][\w.-]+)'),
    re.compile(r'\bonlineLoad\.field\.id=([\w.-]+)'),
    re.compile(r'\b(?:web-search|web-row|load-options):[a-z]+:([\w.-]+)'),
    re.compile(r'\bexample:((?:pd|sc)-[\w.-]+)'),
    # The files a tutorial saves for the user (session.cpp, kTutorialFiles).
    re.compile(r'\{QStringLiteral\("([\w-]+)"\), QStringLiteral\("[\w.-]+\.\w+"\)\}'),
]
PLACES = {
    'app/src': ['session.cpp'],
    'app/tutorials': ['**/*.json'],
    'docs/user': ['lessons/records/*.yml', 'tutorials/*.py', 'tutorials/*.ipynb', 'cli/*/*.md'],
}


def asked() -> dict[str, set[str]]:
    """Each entry asked for, with the files that ask for it."""
    found: dict[str, set[str]] = {}
    for folder, patterns in PLACES.items():
        for pattern in patterns:
            for path in (ROOT / folder).glob(pattern):
                text = path.read_text(encoding='utf-8')
                for form in ASKED:
                    for name in form.findall(text):
                        found.setdefault(name, set()).add(path.relative_to(ROOT).as_posix())
    return found


def main() -> int:
    with tempfile.TemporaryDirectory() as folder:
        with contextlib.redirect_stdout(io.StringIO()):
            build_collection.populate(Path(folder))
        held = {entry['id'] for entry in build_collection.entries_of(Path(folder))}
        newer = build_collection.newer_formats(Path(folder))
    names = asked()
    missing = {name: files for name, files in names.items() if name not in held}
    for name, files in sorted(missing.items()):
        print(f'collection names: no entry {name}, asked for by {", ".join(sorted(files))}')
    for problem in newer:
        print(f'collection formats: {problem}')
    print(f'collection names: {len(names)} asked for, {len(missing)} missing')
    return 1 if missing or newer or not names else 0


if __name__ == '__main__':
    sys.exit(main())
