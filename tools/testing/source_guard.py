# SPDX-License-Identifier: BSD-3-Clause
"""Detect files a test run adds to a Git source checkout."""

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path


def source_files(root: Path) -> set[bytes]:
    git = shutil.which('git')
    if git is None:
        raise RuntimeError('the test source guard requires Git')
    paths = subprocess.check_output(
        [git, 'ls-files', '--others', '--exclude-standard', '-z'], cwd=root
    )
    return set(paths.split(b'\0')) - {b''}


def new_source_files(root: Path, before: set[bytes]) -> str:
    additions = sorted(source_files(root) - before)
    if not additions:
        return ''
    names = '\n'.join(f'  {os.fsdecode(name)!r}' for name in additions)
    return 'test source guard: new files in the source checkout:\n' + names


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('operation', choices=('snapshot', 'check'))
    parser.add_argument('snapshot', type=Path)
    args = parser.parse_args()
    root = Path.cwd()
    if args.operation == 'snapshot':
        args.snapshot.write_bytes(b'\0'.join(sorted(source_files(root))))
        return 0
    before = set(args.snapshot.read_bytes().split(b'\0'))
    if message := new_source_files(root, before):
        print(message, file=sys.stderr)
        return 1
    print('test source guard: no new untracked files in the source checkout')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
