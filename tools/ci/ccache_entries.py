# SPDX-License-Identifier: BSD-3-Clause
"""Remove from a compiler cache what may not be stored, before the cache is saved.

    python3 tools/ci/ccache_entries.py DIRECTORY [--used-since FILE]

A result keeps the diagnostics its compile printed beside the object, so each result in the
directory, restored or new, is extracted and its text checked for source lines. One that quotes a
line or cannot be read is deleted, and so is every file that is neither an entry nor one of
ccache's own small files with its own content. Exit 1 if that cannot end or there is no cache.
--used-since first drops the results that nothing has read or written since FILE was written: a
restored cache otherwise keeps every earlier commit's objects and grows with each save. FILE must
be written once, before the cache is restored. A cache left with less than a tenth of its results
is named and marked `save=false` in the step's output, so an earlier good one stays the newest.
"""

from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import source_lists

# ccache's own files: where each may be (its depth in the cache) and what it holds.
TAG = re.compile(
    rb'Signature: 8a477f597d28d172789f06886806bc55\n'
    rb'# This file is a cache directory tag created by ccache\.\n'
    rb'# For information about cache directory tags, see:\n'
    rb'#\thttps?://[a-z./]+\n'
)
COUNTERS = re.compile(rb'(?:\d{1,20}\n)+')
SETTINGS = re.compile(rb'(?:(?:[a-z_]{3,40} = [\w./:~+-]{0,200})?\n)*')
OWN = {
    'CACHEDIR.TAG': ({1, 2}, TAG),
    'stats': ({1, 2, 3}, COUNTERS),
    'ccache.conf': ({1}, SETTINGS),
}
ENTRY = re.compile(r'[0-9a-f]/(?:[0-9a-f]/)?[0-9a-z]{20,64}[RMW]?')
# How a compiled result begins: ccache's mark, its format version, then type 0; a manifest has 1.
RESULT = re.compile(rb'\xcc\xac.\x00', flags=re.DOTALL)
PASSES = 3
LEAST = 0.1  # the share of its results a cache must keep to be saved


def own(root: Path, path: Path, source: source_lists.Source) -> bool:
    """Whether a file is one of ccache's own, in its place, with its content and none of ours."""
    if path.name not in OWN:
        return False
    depths, content = OWN[path.name]
    inside = len(path.relative_to(root).parts) in depths
    data = path.read_bytes() if inside and path.stat().st_size < 4096 else b''
    quoted = source.is_file(data) or source.quoted_in(data)
    return inside and bool(content.fullmatch(data)) and not quoted


def safe(entry: Path, source: source_lists.Source) -> bool:
    """Whether a cache entry may be saved."""
    inspected = subprocess.run(['ccache', '--inspect', entry], capture_output=True, check=False)
    kind = re.search(rb'^Entry type: \d+ \((\w+)\)', inspected.stdout, flags=re.MULTILINE)
    if inspected.returncode or kind is None:
        return False
    if kind[1] == b'manifest':
        return not source.quoted_in(inspected.stdout)
    with tempfile.TemporaryDirectory() as scratch:
        extracted = subprocess.run(
            ['ccache', '--extract-result', str(entry.resolve())],
            cwd=scratch,
            capture_output=True,
            check=False,
        )
        outputs = [path.read_bytes() for path in Path(scratch).iterdir()]
    if extracted.returncode or not outputs:
        return False
    return not any(
        source.is_file(data) or (source_lists.is_text(data) and source.quoted_in(data))
        for data in outputs
    )


def keep(root: Path, path: Path, source: source_lists.Source) -> bool:
    """Whether a file stays in the cache."""
    if path.is_symlink():
        return False
    if own(root, path, source):
        return True
    return bool(ENTRY.fullmatch(path.relative_to(root).as_posix())) and safe(path, source)


def refuse(error: OSError) -> None:
    """A folder that cannot be listed is not an empty one."""
    raise error


def files(root: Path) -> list[Path]:
    """Everything in the cache that is not a folder, links to folders too."""
    found = []
    for where, folders, names in os.walk(root, onerror=refuse):
        linked = [name for name in folders if (Path(where) / name).is_symlink()]
        found += [Path(where) / name for name in names + linked]
    return sorted(found)


def compiled(root: Path, path: Path) -> bool:
    """Whether a file is a compiled result; its name does not tell it from a manifest."""
    if path.is_symlink() or not ENTRY.fullmatch(path.relative_to(root).as_posix()):
        return False
    with path.open('rb') as stream:
        return bool(RESULT.fullmatch(stream.read(4)))


def results(root: Path) -> int:
    """How many compiled results the cache holds."""
    return sum(compiled(root, path) for path in files(root))


def worth_saving(held: int, left: int) -> bool:
    """Whether enough is left; if not, say so and tell the step that saves."""
    if left and left >= held * LEAST:
        return True
    print(f'::warning::ccache-entries: NOT SAVED: {left} of {held} compiler results are left')
    if output := os.environ.get('GITHUB_OUTPUT'):
        with Path(output).open('a', encoding='utf-8') as stream:
            stream.write('save=false\n')
    return False


def clean(root: Path, source: source_lists.Source) -> tuple[int, int] | None:
    """How many files stay and how many were removed; None when files keep appearing."""
    removed = 0
    for _ in range(PASSES):
        held = files(root)
        with ThreadPoolExecutor(8) as pool:
            kept = pool.map(lambda path: keep(root, path, source), held)
            bad = [path for path, stays in zip(held, kept, strict=True) if not stays]
        for path in bad:
            path.unlink()
        removed += len(bad)
        if not bad:
            return len(held), removed
    return None


def drop_unused(root: Path, since: Path) -> None:
    """Remove the results ccache has not used since a file was written; a hit counts as a use."""
    age = int(time.time() - since.stat().st_mtime) + 1
    command = ['ccache', '--dir', root, '--evict-older-than', f'{age}s']
    subprocess.run(command, check=True, stdout=subprocess.DEVNULL)


def trim(root: Path, since: Path | None) -> tuple[int, int] | None:
    """Drop what the job did not use, then what may not be stored."""
    if since is not None:
        if not since.is_file():
            raise FileNotFoundError(0, 'no time mark', str(since))
        drop_unused(root, since)
    source = source_lists.Source()
    source.blobs  # noqa: B018 - a missing list refuses whatever the cache holds
    return clean(root, source)


def main() -> int:
    """Delete what may not be saved and say how many."""
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('directory', type=Path)
    parser.add_argument('--used-since', type=Path, metavar='FILE')
    args = parser.parse_args()
    root = args.directory.expanduser()
    if not root.is_dir() or root.is_symlink():
        print(f'ccache-entries: REFUSED: {root} is not a cache directory', file=sys.stderr)
        return 1
    try:
        held = results(root)
        counted = trim(root, args.used_since)
        left = results(root)
    except source_lists.UnavailableError as missing:
        print(f'ccache-entries: REFUSED: the list {missing} is unavailable', file=sys.stderr)
        return 1
    except OSError as error:
        print(f'ccache-entries: REFUSED: {error.filename} cannot be read', file=sys.stderr)
        return 1
    except subprocess.CalledProcessError as error:
        print(f'ccache-entries: REFUSED: {error}', file=sys.stderr)
        return 1
    if counted is None:
        print('ccache-entries: REFUSED: files kept appearing', file=sys.stderr)
        return 1
    print(f'ccache-entries: {counted[0]} files kept, {counted[1]} removed')
    worth_saving(held, left)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
