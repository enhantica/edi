# SPDX-License-Identifier: BSD-3-Clause
"""Transfer the Windows app build to test shards and matching CI runs (ADR-0121).

The app and its QML modules are linked into the executables. Both jobs use the same frozen
installer environment for Qt and its plugins. The handoff includes the app, Qt test runner,
assistant process guard and CLI, in the same paths the producer used.
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import sys
from pathlib import Path

import crysta_sdk
from edi_native import git, sha256

ROOT = Path(__file__).resolve().parents[2]
LOCK = ROOT / 'tools' / 'installer' / 'pixi.lock'
MANIFEST = 'windows-app.json'
PROGRAMS = (
    'app/edi_app.exe',
    'app/edi_app_tests.exe',
    'app/edi_assistant_guard.exe',
    'app/cli/easydiffraction.exe',
)


def identity(sdk: Path, attempt: str, run: str | None = None) -> dict:
    """Observe the run, checkout and runtime inputs independently in both jobs."""
    run = run if run is not None else os.environ.get('GITHUB_RUN_ID', '')
    workspace = os.environ.get('GITHUB_WORKSPACE', '')
    if not run.isdecimal() or not attempt.isdecimal() or int(attempt) < 1:
        raise ValueError('Windows app artifacts require the producer run and attempt')
    if not workspace or Path(workspace).resolve() != ROOT.resolve() or sys.platform != 'win32':
        raise ValueError('Windows app artifacts require their Windows checkout and workspace')
    env = Path(sys.prefix).resolve()
    packaging = LOCK.parent / '.pixi' / 'envs' / 'default'
    if env != packaging.resolve():
        raise ValueError('Windows app artifacts require the locked installer environment')
    packages = sorted(item.name for item in (env / 'conda-meta').glob('*.json'))
    if not packages:
        raise ValueError('The installer environment has no installed Conda package records')
    manifest = crysta_sdk.check(sdk, 'win-64', lockfile=LOCK, environment='default')
    pin = crysta_sdk.pinned(git('show', 'HEAD:pixi.toml'))
    if manifest['source_sha'] != pin:
        raise ValueError('The Windows app requires the committed crysta SDK pin')
    return {
        'schema': 1,
        'run': run,
        'attempt': attempt,
        'workspace': str(ROOT.resolve()),
        'source': git('rev-parse', 'HEAD'),
        'tree': git('rev-parse', 'HEAD^{tree}'),
        'version': git('describe', '--tags', '--always'),
        'installer_lock_sha256': sha256(LOCK),
        'packages': packages,
        'crysta_sha': pin,
        'crysta_sdk_sha256': sha256(sdk / crysta_sdk.MANIFEST),
        'crysta_library_sha256': sha256(sdk / crysta_sdk.tested_paths('win-64')[0]),
    }


def program_digests(folder: Path) -> dict[str, str]:
    """Require the executable set and record each file's exact bytes."""
    found = {}
    for name in PROGRAMS:
        path = folder / name
        if not path.is_file() or path.is_symlink() or path.stat().st_size == 0:
            raise ValueError(f'The Windows app artifact is missing {name}')
        found[name] = sha256(path)
    return found


def copy_programs(source: Path, target: Path) -> None:
    """Keep the original build layout, including the guard beside the app and its runner."""
    for name in PROGRAMS:
        path = target / name
        path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source / name, path)


def pack(source: Path, out: Path, sdk: Path) -> None:
    """Keep the checked executable set, bound to this run's exact app build inputs."""
    attempt = os.environ.get('GITHUB_RUN_ATTEMPT', '')
    record = identity(sdk, attempt) | {'programs': program_digests(source)}
    out.mkdir(parents=True)
    copy_programs(source, out)
    (out / MANIFEST).write_text(json.dumps(record, indent=2) + '\n', encoding='utf-8')
    with Path(os.environ['GITHUB_OUTPUT']).open('a', encoding='utf-8') as output:
        print(f'app_attempt={attempt}', file=output)
    print(f'Windows app artifact: packed {record["source"]} from attempt {attempt}')


def restore(artifact: Path, target: Path, sdk: Path, attempt: str, run: str | None = None) -> None:
    """Refuse foreign, incomplete or changed artifacts before copying any executable."""
    recorded = json.loads((artifact / MANIFEST).read_text(encoding='utf-8'))
    expected = identity(sdk, attempt) if run is None else identity(sdk, attempt, run)
    expected |= {'programs': program_digests(artifact)}
    if not isinstance(recorded, dict):
        raise TypeError('The Windows app artifact manifest is not an object')
    # A release tag set after the build renames the same commit, so the name stays the producer's.
    differences = sorted(key for key in (recorded.keys() | expected.keys()) - {'version'}
                         if recorded.get(key) != expected.get(key))  # fmt: skip
    if differences:
        raise ValueError(f'The Windows app artifact disagrees on {", ".join(differences)}')
    target.mkdir(parents=True)
    copy_programs(artifact, target)
    if program_digests(target) != expected['programs']:
        raise ValueError('The restored Windows app differs from the checked artifact')
    print(f'Windows app artifact: restored {expected["source"]} from attempt {attempt}')


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n', 1)[0])
    parser.add_argument('--artifact', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--attempt')
    parser.add_argument('--run')
    parser.add_argument('--pack', action='store_true')
    args = parser.parse_args()
    if args.pack and (args.run or args.attempt):
        parser.error('Packing records only the current run and attempt')
    if not args.pack and not args.attempt:
        parser.error('Restoring requires the producer attempt')
    try:
        sdk = crysta_sdk.fetch('win-64')
        if args.pack:
            pack(args.work, args.artifact, sdk)
        else:
            restore(args.artifact, args.work, sdk, args.attempt, args.run)
    except (OSError, TypeError, ValueError) as error:
        raise SystemExit(f'Windows app artifact: {error}') from error


if __name__ == '__main__':
    main()
