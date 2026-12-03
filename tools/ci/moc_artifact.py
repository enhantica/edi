# SPDX-License-Identifier: BSD-3-Clause
"""Share generated moc sources between static-analysis jobs of the same platform."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import subprocess
from pathlib import Path, PurePosixPath

RUNNER_IMAGE_MISMATCH = 3


class RunnerImageMismatchError(ValueError):
    """The runner image changed between the producer and consumer jobs."""


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def identity(tree: Path) -> dict:
    configs = sorted(tree.rglob('AutogenInfo.json'))
    if not configs:
        raise ValueError(f'{tree} has no CMake autogen configurations')
    return {
        'commit': subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip(),
        'run': os.environ['GITHUB_RUN_ID'],
        'platform': os.environ['APP_PLATFORM'],
        'sdk': os.environ['CRYSTA_SOURCE_SHA'],
        'image': os.environ.get('ImageVersion'),  # noqa: SIM112
        'workspace': Path.cwd().as_posix(),
        'commands': digest(tree / 'compile_commands.json'),
        'autogen': {path.relative_to(tree).as_posix(): digest(path) for path in configs},
    }


def generated(name: str) -> bool:
    path = PurePosixPath(name)
    return (
        not path.is_absolute()
        and '..' not in path.parts
        and '\\' not in name
        and ':' not in name
        and any(part.endswith('_autogen') for part in path.parts[:-1])
        and path.suffix in {'.cpp', '.moc', '.h', '.hpp'}
    )


def copy(source: Path, dest: Path, name: str) -> None:
    src, dst = source / name, dest / name
    if not src.is_file() or src.is_symlink() or not dst.resolve().is_relative_to(dest.resolve()):
        raise ValueError(f'invalid generated file {name}')
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, dst)


def pack(tree: Path, bundle: Path) -> None:
    receipt = identity(tree)
    files = sorted(
        name
        for path in tree.rglob('*')
        if path.is_file() and generated(name := path.relative_to(tree).as_posix())
    )
    if not files:
        raise ValueError(f'{tree} has no generated moc files')
    bundle.mkdir(parents=True)
    for name in files:
        copy(tree, bundle / 'files', name)
    receipt['files'] = {name: digest(bundle / 'files' / name) for name in files}
    (bundle / 'receipt.json').write_text(
        json.dumps(receipt, sort_keys=True) + '\n', encoding='utf-8'
    )
    print(f'moc: packed {len(files)} generated files')


def restore(tree: Path, bundle: Path) -> None:
    receipt = json.loads((bundle / 'receipt.json').read_text(encoding='utf-8'))
    files = receipt.pop('files')
    expected = identity(tree)
    if receipt != expected:
        same_build = all(
            receipt[key] == expected[key] for key in ('commit', 'run', 'platform', 'sdk')
        )
        if same_build and receipt['image'] != expected['image']:
            raise RunnerImageMismatchError('producer and analyzer used different runner images')
        raise ValueError('moc producer and analyzer configurations differ')
    if not files:
        raise ValueError('the moc receipt contains no files')
    for name, sha in files.items():
        path = bundle / 'files' / name
        if not generated(name) or path.is_symlink() or digest(path) != sha:
            raise ValueError(f'moc artifact has an invalid file: {name}')
    for name in files:
        copy(bundle / 'files', tree, name)
    print(f'moc: restored {len(files)} generated files')


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('pack', 'restore'))
    parser.add_argument('tree', type=Path)
    parser.add_argument('bundle', type=Path)
    args = parser.parse_args()
    try:
        (pack if args.action == 'pack' else restore)(args.tree, args.bundle)
    except RunnerImageMismatchError as error:
        parser.exit(RUNNER_IMAGE_MISMATCH, f'moc: {error}\n')
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, f'moc: {error}\n')


if __name__ == '__main__':
    main()
