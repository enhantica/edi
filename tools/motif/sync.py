#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Copy the icon set built in enhantica/motif into edi, or check the copies (ADR-0127).

  sync.py [<40-hex motif commit>]   copy that commit's build (default: the pinned one) and pin it
  sync.py --check                   do edi's copies match the pin?
  sync.py --check --against-motif   ...and does the pin match motif's build at that commit?

The pin is tools/motif/pin.json: the motif commit and the SHA-256 of every file taken from it.
motif is read from MOTIF_REPO (a URL or a local clone), by default its GitHub repository.
"""

from __future__ import annotations

import hashlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PIN = ROOT / 'tools/motif/pin.json'
REPOSITORY = os.environ.get('MOTIF_REPO', 'https://github.com/enhantica/motif.git')
CACHE = Path(os.environ.get('XDG_CACHE_HOME', Path.home() / '.cache')) / 'edi-motif.git'
REPORT = ROOT / 'data/report/report.js'
BEGIN = '// BEGIN GENERATED REPORT ICONS\n'
END = '// END GENERATED REPORT ICONS\n'

# Every file edi takes from motif's dist/, and where it goes.
FILES = {
    'dist/ed-solid.ttf': 'app/resources/fonts/Icons/ed-solid.ttf',
    'dist/ed-light.ttf': 'app/resources/fonts/Icons/ed-light.ttf',
    'dist/ed-tech.ttf': 'app/resources/fonts/Icons/ed-tech.ttf',
    'dist/ed-solid.woff2': 'website/surfaces/docs/assets/gui-icons/ed-solid.woff2',
    'dist/ed-light.woff2': 'website/surfaces/docs/assets/gui-icons/ed-light.woff2',
    'dist/ed-tech.woff2': 'website/surfaces/docs/assets/gui-icons/ed-tech.woff2',
    'dist/IconGlyphs.js': 'app/qml/Base/Gui/Style/IconGlyphs.js',
    'dist/icons.json': 'website/icons.json',
    'dist/report-icons.js': 'data/report/report.js',  # the marked block, markers included
}
# The icon sources and builder live only in motif.
SOURCES = ('icons', 'tools/icons')


class RefusedError(Exception):
    """The pin, the copies or motif's build cannot be proven."""


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def report_block(text: str) -> tuple[str, str, str]:
    """Split report.js around its generated icon block."""
    before, begin, rest = text.partition(BEGIN)
    block, end, after = rest.partition(END)
    if not begin or not end or BEGIN in after:
        raise RefusedError(f'{REPORT.relative_to(ROOT)}: needs exactly one generated icon block')
    return before, begin + block + end, after


def local(source: str) -> bytes:
    """What edi holds for one motif file."""
    path = ROOT / FILES[source]
    if not path.is_file():
        raise RefusedError(f'{FILES[source]} is missing')
    if source == 'dist/report-icons.js':
        return report_block(path.read_text(encoding='utf-8'))[1].encode()
    return path.read_bytes()


def read_pin() -> dict:
    try:
        pin = json.loads(PIN.read_text(encoding='utf-8'))
    except (OSError, ValueError) as error:
        raise RefusedError(f'{PIN.relative_to(ROOT)}: {error}') from None
    if not re.fullmatch(r'[0-9a-f]{40}', str(pin.get('commit'))):
        raise RefusedError(f'{PIN.relative_to(ROOT)}: commit must be a 40-hex motif sha')
    if sorted(pin.get('files', {})) != sorted(FILES):
        raise RefusedError(f'{PIN.relative_to(ROOT)}: files must be exactly {sorted(FILES)}')
    return pin


def motif(commit: str) -> dict[str, bytes]:
    """Fetch one motif commit into a cache outside the tree and read its build."""
    if not CACHE.exists():
        subprocess.run(['git', 'init', '-q', '--bare', str(CACHE)], check=True)
    fetched = subprocess.run(
        ['git', '-C', str(CACHE), 'fetch', '-q', '--depth', '1', REPOSITORY, commit],
        capture_output=True,
        check=False,
    )
    if fetched.returncode:
        raise RefusedError(f'cannot fetch motif {commit} from {REPOSITORY}')
    build = {}
    for source in FILES:
        shown = subprocess.run(
            ['git', '-C', str(CACHE), 'show', f'{commit}:{source}'],
            capture_output=True,
            check=False,
        )
        if shown.returncode:
            raise RefusedError(f'motif {commit} has no {source}')
        build[source] = shown.stdout
    return build


def check(*, against_motif: bool) -> None:
    pin = read_pin()
    stale = [FILES[s] for s, h in sorted(pin['files'].items()) if digest(local(s)) != h]
    if stale:
        raise RefusedError('differs from the pinned motif build: ' + ', '.join(stale))
    left = [s for s in SOURCES if (ROOT / s).exists()]
    if left:
        raise RefusedError('icon sources belong in motif, not edi: ' + ', '.join(left))
    if against_motif:
        build = motif(pin['commit'])
        wrong = [s for s in FILES if digest(build[s]) != pin['files'][s]]
        if wrong:
            raise RefusedError(f'pin does not match motif {pin["commit"]}: ' + ', '.join(wrong))
    print(f'motif icons match {pin["commit"][:12]}' + (' and its build' if against_motif else ''))


def sync(commit: str) -> None:
    build = motif(commit)
    for source, data in build.items():
        target = ROOT / FILES[source]
        if source == 'dist/report-icons.js':
            before, _, after = report_block(target.read_text(encoding='utf-8'))
            target.write_text(before + data.decode() + after, encoding='utf-8')
        else:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
    files = {s: digest(build[s]) for s in sorted(FILES)}
    PIN.write_text(json.dumps({'commit': commit, 'files': files}, indent=2) + '\n')
    print(f'synced motif {commit[:12]}')


def run(argv: list[str]) -> bool:
    """Do what the arguments ask; False for arguments it does not take."""
    if argv[:1] == ['--check'] and argv[1:] in ([], ['--against-motif']):
        check(against_motif=argv[1:] == ['--against-motif'])
    elif not argv:
        sync(read_pin()['commit'])
    elif len(argv) == 1 and re.fullmatch(r'[0-9a-f]{40}', argv[0]):
        sync(argv[0])
    else:
        return False
    return True


def main(argv: list[str]) -> int:
    try:
        known = run(argv)
    except RefusedError as error:
        print(f'motif: {error}', file=sys.stderr)
        return 1
    if not known:
        print(__doc__, file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
