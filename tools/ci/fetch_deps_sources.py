# SPDX-License-Identifier: BSD-3-Clause
"""Unpack the pinned HDF5, zlib, HighFive and whisper sources into build/ci/_deps, as CMake would.

python3 tools/ci/fetch_deps_sources.py

A job that restores the native build gets no fetched sources with it: the stored-source check
refuses third-party source in an artifact. The locked dependency check configures again and reads
them, so they come from the addresses and checksums cmake/EdiHdf5.cmake and EdiWhisper.cmake pin.
"""

from __future__ import annotations

import hashlib
import re
import shutil
import sys
import tarfile
import tempfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DECLARATIONS = [ROOT / 'cmake' / 'EdiHdf5.cmake', ROOT / 'cmake' / 'EdiWhisper.cmake']
TARGET = ROOT / 'build' / 'ci' / '_deps'


def declared(text: str) -> list[tuple[str, str, str]]:
    """Each FetchContent_Declare as (name, first URL, SHA-256), its set() values filled in."""
    values = dict(re.findall(r'^set\((\w+)\s+(\S+)\)', text, re.MULTILINE))

    def fill(word: str) -> str:
        return re.sub(r'\$\{(\w+)\}', lambda m: values[m.group(1)], word)

    found = []
    for name, body in re.findall(r'FetchContent_Declare\((\w+)(.*?)\)\n', text, re.DOTALL):
        url = re.search(r'\bURL\s+(\S+)', body)
        digest = re.search(r'URL_HASH\s+SHA256=(\S+)', body)
        if not (url and digest):
            sys.exit(f'fetch-deps-sources: {name} names no URL and SHA-256')
        found.append((name, fill(url.group(1)), fill(digest.group(1))))
    return found


def unpack(name: str, url: str, sha256: str) -> None:
    """Download, check and unpack one archive into <lower-case name>-src, minus its top folder."""
    target = TARGET / f'{name.lower()}-src'
    with tempfile.TemporaryDirectory() as scratch:
        archive = Path(scratch) / 'source.tar.gz'
        with urllib.request.urlopen(url, timeout=600) as response, archive.open('wb') as out:  # noqa: S310
            shutil.copyfileobj(response, out)
        actual = hashlib.sha256(archive.read_bytes()).hexdigest()
        if actual != sha256:
            sys.exit(f'fetch-deps-sources: {url} has SHA-256 {actual}, not the pinned {sha256}')
        unpacked = Path(scratch) / 'unpacked'
        with tarfile.open(archive) as tar:
            tar.extractall(unpacked, filter='data')
        # Entries may be named ./hdf5-2.2.0/..., so look at what was unpacked, not at the names.
        top = list(unpacked.iterdir())
        if len(top) != 1 or not top[0].is_dir():
            sys.exit(f'fetch-deps-sources: {url} does not hold one top folder')
        shutil.rmtree(target, ignore_errors=True)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.move(top[0], target)
    print(f'fetch-deps-sources: {target.relative_to(ROOT)} from {url}')


def main() -> int:
    for declarations in DECLARATIONS:
        for name, url, sha256 in declared(declarations.read_text(encoding='utf-8')):
            unpack(name, url, sha256)
    return 0


if __name__ == '__main__':
    sys.exit(main())
