#!/usr/bin/env python3
"""Nothing in the app reaches ISODISTORT.

crysta computes the magnetic irreps, order-parameter directions and symmetry modes offline, and
ISODISTORT is only the reference its nightly job compares against. This check fails on
``iso.byu.edu``, ``isodistortform`` or ``isodistort.php`` under ``core/``, ``lib/``, ``app/`` and
``cli/``. It gates the host, not an HTTP client: the collection download in ``lib/edi`` and the
app's online fetch are negative controls, never flagged.

Run: ``python tools/checks/no_isodistort_access.py`` (a lint step). Exit 0 when clean, 1 with one
line per site. ``--self-test`` checks the predicate on a planted line and on the controls.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GATED = ('core', 'lib', 'app', 'cli')
CONTROLS = ('lib/edi/_collection.py', 'app/src/online_fetch.cpp')
PATTERN = re.compile(r'iso\.byu\.edu|isodistortform|isodistort\.php', re.IGNORECASE)
TEXT = {
    '.hpp',
    '.cpp',
    '.h',
    '.c',
    '.py',
    '.pyi',
    '.qml',
    '.js',
    '.toml',
    '.yaml',
    '.yml',
    '.json',
    '.tsv',
    '.txt',
    '.cmake',
    '.in',
}


def sites(root: Path) -> list[str]:
    """List every gated line naming the service, as ``path:line: text``."""
    found: list[str] = []
    for top in GATED:
        base = root / top
        if not base.is_dir():
            continue
        for path in sorted(base.rglob('*')):
            if not path.is_file() or path.suffix not in TEXT:
                continue
            try:
                lines = path.read_text(encoding='utf-8').splitlines()
            except UnicodeDecodeError:
                continue
            for number, line in enumerate(lines, 1):
                if PATTERN.search(line):
                    relative = path.relative_to(root).as_posix()
                    found.append(f'{relative}:{number}: {line.strip()[:120]}')
    return found


def self_test(root: Path) -> int:
    """Check the predicate: a planted line is found, the network controls are not."""
    planted = 'url = "https://iso.byu.edu/isodistortform.php"'
    if not PATTERN.search(planted):
        sys.stdout.write('no_isodistort_access: the pattern misses a planted address\n')
        return 1
    missing = [c for c in CONTROLS if not (root / c).is_file()]
    if missing:
        sys.stdout.write(f'no_isodistort_access: control missing: {", ".join(missing)}\n')
        return 1
    flagged = [s for s in sites(root) if any(s.startswith(c) for c in CONTROLS)]
    if flagged:
        sys.stdout.write('no_isodistort_access: a network control is flagged\n')
        return 1
    sys.stdout.write('no_isodistort_access: self-test passed\n')
    return 0


def main(argv: list[str]) -> int:
    """Run the check, or its self-test with ``--self-test``."""
    if '--self-test' in argv[1:]:
        return self_test(ROOT)
    found = sites(ROOT)
    for site in found:
        sys.stdout.write(site + '\n')
    if found:
        sys.stdout.write(
            f'no_isodistort_access: {len(found)} site(s) reach the reference service\n'
        )
        return 1
    sys.stdout.write('no_isodistort_access: the app never reaches ISODISTORT\n')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
