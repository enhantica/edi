#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Copy the icon set built in enhantica/motif into edi, or check the copies (ADR-0127).

  sync.py [<40-hex motif commit>]   copy that commit's build (default: the pinned one) and pin it
  sync.py --check                   do edi's copies equal motif's build at the pinned commit?
  sync.py --check --offline         do they match the pin's hashes? (a fork's pull request
                                    cannot read motif; never the whole proof)

The pin is tools/motif/pin.json: the motif commit and the SHA-256 of every file taken from it.
motif is read from MOTIF_REPO (a URL or a local clone), by default its GitHub repository, with the
token in MOTIF_TOKEN when one is set (CI) or the caller's own git credentials.
"""

from __future__ import annotations

import base64
import contextlib
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
from collections.abc import Iterator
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
    if text.count(BEGIN) != 1 or text.count(END) != 1 or text.index(BEGIN) > text.index(END):
        raise RefusedError(f'{REPORT.relative_to(ROOT)}: needs exactly one generated icon block')
    before, begin, rest = text.partition(BEGIN)
    block, end, after = rest.partition(END)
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
    auth = []
    if os.environ.get('MOTIF_TOKEN'):
        basic = base64.b64encode(f'x-access-token:{os.environ["MOTIF_TOKEN"]}'.encode()).decode()
        auth = ['-c', f'http.extraheader=AUTHORIZATION: basic {basic}']
    fetched = subprocess.run(
        ['git', '-C', str(CACHE), *auth, 'fetch', '-q', '--depth', '1', REPOSITORY, commit],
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
    block = build['dist/report-icons.js'].decode()
    if (
        not block.startswith(BEGIN)
        or not block.endswith(END)
        or block.count(BEGIN) + block.count(END) != 2
    ):
        raise RefusedError(f'motif {commit}: dist/report-icons.js is not one marked block')
    return build


def check(*, offline: bool) -> None:
    pin = read_pin()
    left = [s for s in SOURCES if (ROOT / s).exists()]
    if left:
        raise RefusedError('icon sources belong in motif, not edi: ' + ', '.join(left))
    stale = [FILES[s] for s, h in sorted(pin['files'].items()) if digest(local(s)) != h]
    if stale:
        raise RefusedError('differs from the pin: ' + ', '.join(stale))
    if offline:
        print(f'motif icons match the pin {pin["commit"][:12]} (motif itself not read)')
        return
    # The pin's hashes are edi's own file; only motif's build proves what the copies should be.
    build = motif(pin['commit'])
    wrong = [
        FILES[s] for s in FILES if local(s) != build[s] or digest(build[s]) != pin['files'][s]
    ]
    if wrong:
        raise RefusedError(f'differs from motif {pin["commit"][:12]}: ' + ', '.join(wrong))
    print(f'motif icons equal motif {pin["commit"][:12]}')


@contextlib.contextmanager
def locked() -> Iterator[None]:
    """Hold the checkout's sync lock, so two syncs never interleave; a second one refuses."""
    path = ROOT / 'build/motif-sync.lock'
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('a+b') as file:
        if os.name == 'nt':
            import msvcrt  # noqa: PLC0415 - Windows only

            take = lambda: msvcrt.locking(file.fileno(), msvcrt.LK_NBLCK, 1)  # noqa: E731
        else:
            import fcntl  # noqa: PLC0415 - POSIX only

            take = lambda: fcntl.flock(file.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)  # noqa: E731
        try:
            take()
        except OSError:
            raise RefusedError('another motif sync is running in this checkout') from None
        yield


def stage(contents: dict[Path, bytes]) -> dict[Path, Path]:
    """Write each new file beside its target under a name no other run shares."""
    staged: dict[Path, Path] = {}
    try:
        for target, data in contents.items():
            target.parent.mkdir(parents=True, exist_ok=True)
            handle, name = tempfile.mkstemp(prefix=f'.{target.name}.', dir=target.parent)
            staged[target] = Path(name)
            with os.fdopen(handle, 'wb') as file:
                file.write(data)
    except OSError as error:
        for temporary in staged.values():
            temporary.unlink(missing_ok=True)
        raise RefusedError(f'cannot stage the new files: {error}') from None
    return staged


def publish(staged: dict[Path, Path], previous: dict[Path, bytes | None]) -> None:
    """Rename every staged file onto its target; on a failure put back every replaced one."""
    done: list[Path] = []
    try:
        for target, temporary in staged.items():
            temporary.replace(target)
            done.append(target)
    except OSError as error:
        lost = []
        for target in done:
            try:
                if previous[target] is None:
                    target.unlink(missing_ok=True)
                else:
                    target.write_bytes(previous[target])
            except OSError:
                lost.append(target.relative_to(ROOT).as_posix())
        for temporary in staged.values():
            with contextlib.suppress(OSError):
                temporary.unlink(missing_ok=True)
        if lost:
            raise RefusedError(
                f'cannot replace the copies ({error}); NOT restored: ' + ', '.join(lost)
            ) from None
        raise RefusedError(f'cannot replace the copies, put back as they were: {error}') from None


def sync(commit: str) -> None:
    """Replace every copy and the pin, or none: all is read and checked before a write."""
    build = motif(commit)
    with locked():
        contents = {}
        for source, data in build.items():
            target = ROOT / FILES[source]
            contents[target] = data
            if source == 'dist/report-icons.js':
                before, _, after = report_block(target.read_text(encoding='utf-8'))
                contents[target] = (before + data.decode() + after).encode()
        files = {s: digest(build[s]) for s in sorted(FILES)}
        contents[PIN] = (json.dumps({'commit': commit, 'files': files}, indent=2) + '\n').encode()
        odd = [
            str(t.relative_to(ROOT))
            for t in contents
            if t.is_symlink() or (t.exists() and not t.is_file())
        ]
        if odd:
            raise RefusedError('not a regular file: ' + ', '.join(odd))
        # What a rollback restores, read before anything is written.
        previous = {t: t.read_bytes() if t.exists() else None for t in contents}
        # The pin goes last: an interrupted run leaves a pin that no longer matches; lint says so.
        publish(stage(contents), previous)
    print(f'synced motif {commit[:12]}')


def run(argv: list[str]) -> bool:
    """Do what the arguments ask; False for arguments it does not take."""
    if argv[:1] == ['--check'] and argv[1:] in ([], ['--offline']):
        check(offline=argv[1:] == ['--offline'])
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
