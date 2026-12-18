# SPDX-License-Identifier: BSD-3-Clause
"""Take a crysta commit's archives from the crysta-pin run that built them (edi ADR-0145).

    python3 tools/ci/crysta_archives.py recipe
        the digest of the files that decide how an archive is built
    python3 tools/ci/crysta_archives.py take --sha SHA --archives DIR PLATFORM...
        each platform's archive, checksum and record into DIR/<platform>, checked as ADR-0083 asks

A run never builds what is missing. It waits only while a crysta-pin run at its own commit is
still going, as on a pull request that moves the pin, and otherwise refuses by name at once.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import subprocess
import sys
import time
from pathlib import Path

from crysta_sdk import PLATFORMS
from crysta_sdk_reuse import index_name, newest_run

ROOT = Path(__file__).resolve().parents[2]
PRODUCER = (
    '.github/workflows/crysta-sdk.yml',
    '.github/actions/setup-pixi/action.yml',
    '.github/actions/crysta-source/action.yml',
    'tools/ci/pixi-launcher.sh',
    'tools/ci/crysta-compile.sh',
    'tools/ci/crysta_sdk.py',
    'tools/ci/crysta_sdk_record.py',
    'tools/ci/crysta_subject.py',
    'tools/ci/crysta_fetch.py',
    'tools/ci/wasm-env.sh',
)
WORKFLOW = 'crysta-pin.yml'
DEADLINE = 4 * 3600  # an archive's own build and its queue
PAUSE = 30
GRACE = 120  # both workflows of one event are created within this


def recipe() -> str:
    """What built the archives, the same for every run of one tree."""
    digest = hashlib.sha256()
    for name in PRODUCER:
        digest.update(name.encode() + b'\0' + (ROOT / name).read_bytes() + b'\0')
    return digest.hexdigest()


def gh(*args: str) -> str:
    """One call of the GitHub CLI, tried three times."""
    for left in (2, 1, 0):
        run = subprocess.run(['gh', *args], capture_output=True, text=True, check=False)
        if run.returncode == 0:
            return run.stdout
        if left:
            time.sleep(10)
    raise SystemExit(f'crysta-archives: gh {args[0]} failed: {run.stderr.strip()[:200]}')


def producing(repo: str, head: str) -> bool:
    """Whether a crysta-pin run at this commit has not ended."""
    listed = gh('api', f'repos/{repo}/actions/workflows/{WORKFLOW}/runs?head_sha={head}')
    return any(run.get('status') != 'completed' for run in json.loads(listed)['workflow_runs'])


def found(repo: str, name: str, head: str) -> str:
    """The run that holds this index, waiting while the pin's own run may still make it."""
    started = time.monotonic()
    while True:
        # The runs are read first: one that ends between the two reads has indexed its archive.
        going = producing(repo, head)
        listed = json.loads(gh('api', f'repos/{repo}/actions/artifacts?name={name}&per_page=100'))
        if run := newest_run(listed.get('artifacts') or [], name):
            return run
        waited = time.monotonic() - started
        if waited > DEADLINE or (not going and waited > GRACE):
            return ''
        time.sleep(PAUSE)


def take(repo: str, sha: str, platform: str, archives: Path, made: str, head: str) -> None:
    """One platform's archive, with the record that names its build, or a refusal."""
    name = index_name(platform, sha, made)
    run = found(repo, name, head)
    if not run:
        raise SystemExit(
            f'crysta-archives: REFUSED: no crysta-pin run holds {platform} of crysta {sha}: '
            f'run {WORKFLOW} for it first'
        )
    folder = archives / platform
    artifact = f'edi-crysta-sdk-{platform}'
    gh('run', 'download', run, '--repo', repo, '--name', artifact, '--dir', str(folder))
    record = [sys.executable, str(ROOT / 'tools/ci/crysta_sdk_record.py'), 'show']
    record += ['--archives', str(folder), '--sha', sha, '--platform', platform, '--recipe', made]
    if code := subprocess.run(record, check=False).returncode:
        raise SystemExit(code)
    print(f'crysta-archives: {platform} from run {run}')


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    sub.add_parser('recipe')
    taken = sub.add_parser('take')
    taken.add_argument('--sha', required=True)
    taken.add_argument('--archives', required=True, type=Path)
    taken.add_argument('platforms', nargs='+', choices=PLATFORMS)
    args = parser.parse_args()
    if args.command == 'recipe':
        print(recipe())
        return 0
    repo, head = os.environ['GITHUB_REPOSITORY'], os.environ['HEAD_SHA']
    for platform in args.platforms:
        take(repo, args.sha, platform, args.archives, recipe(), head)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
