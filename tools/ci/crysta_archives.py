# SPDX-License-Identifier: BSD-3-Clause
"""Take a crysta commit's archives from the crysta-pin run that built them (edi ADR-0147).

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
import re
import subprocess
import sys
import time
from pathlib import Path

from crysta_sdk import PLATFORMS
from crysta_sdk_reuse import index_name, trusted

ROOT = Path(__file__).resolve().parents[2]
# The scripts that compile, pack and record an archive, and the pixi version that installs its
# locked environment. Fetching the source (crysta_fetch.py, its action), setting pixi up and naming
# the run change no byte of an archive, so editing them builds nothing again.
PRODUCER = (
    'tools/ci/pixi-launcher.sh',
    'tools/ci/crysta-compile.sh',
    'tools/ci/crysta_sdk.py',
    'tools/ci/crysta_sdk_record.py',
    'tools/ci/wasm-env.sh',
    'tools/ci/wasm-toolchain.sh',
)
# wasm32 and linux-64-tsan compile in edi's own app environment, so its locked Linux packages
# decide their bytes as crysta's lock decides the native archives'.
LOCK = 'pixi.lock'
LOCK_ENVIRONMENT = 'app'
# The workflow counts without its comments and without the steps that only fetch, set up, cache or
# hand files on; what stays is what runs: the jobs' runners, matrix and settings, and each command.
WORKFLOW_FILE = '.github/workflows/crysta-sdk.yml'
# Every file the recipe reads: a job that computes it must check each of them out.
INPUTS = (WORKFLOW_FILE, LOCK, *PRODUCER)
PASSIVE = re.compile(
    rb'uses: (?:\./\.github/actions/(?:setup-pixi|crysta-source|store)'
    rb'|actions/(?:checkout|cache|cache/restore|cache/save|upload-artifact|download-artifact|setup-python)'
    rb')(?:@\S+)?\s*$'
)
QUIET_KEY = re.compile(rb'^\s*(?:- )?(?:name|timeout-minutes):')


def locked_packages(
    text: str, environment: str = LOCK_ENVIRONMENT, subdir: str = 'linux-64'
) -> bytes:
    """The package entries the lock holds for one environment on one platform, or a refusal."""
    lines = text.splitlines()
    name = subdir
    for at, line in enumerate(lines):
        if (
            line.startswith('- name: ')
            and at + 1 < len(lines)
            and lines[at + 1].strip() == f'subdir: {subdir}'
        ):
            name = line.removeprefix('- name: ').strip()
    found: list[str] = []
    where = ''
    for line in lines:
        if line in {'environments:', 'packages:'} or not line.startswith(' '):
            where = line if line == 'environments:' else ''
            continue
        if where.startswith('environments:') and line == f'  {environment}:':
            where = 'environment'
        elif where == 'environment' and line.startswith('  ') and not line.startswith('   '):
            where = 'environments:'
        elif where == 'environment' and line == f'      {name}:':
            where = 'platform'
        elif where == 'platform' and line.startswith('      - '):
            found.append(line.strip())
        elif where == 'platform':
            where = 'environment'
    if not found:
        raise SystemExit(f'crysta-archives: {LOCK} holds no {environment} packages for {subdir}')
    return '\n'.join(found).encode()


def workflow_recipe(text: bytes) -> bytes:
    """The workflow's lines that decide an archive's bytes."""
    kept: list[bytes] = []
    block: list[bytes] = []
    dash = -1
    for raw in [*text.split(b'\n'), b'']:
        line, bare = raw, raw.strip()
        indent = len(line) - len(line.lstrip())
        if block and (not bare or indent <= dash) and not bare.startswith(b'#'):
            if not any(PASSIVE.search(entry.strip()) for entry in block):
                kept += block
            block, dash = [], -1
        if not bare or bare.startswith(b'#'):
            continue
        if bare.startswith(b'- ') and dash < 0:
            block, dash = [b'-'], indent
            line = line[:indent] + b'  ' + line[indent + 2 :]
        if QUIET_KEY.match(line):
            continue
        if block:
            block.append(line)
        else:
            kept.append(line)
    return b'\n'.join(kept)


WORKFLOW = 'crysta-pin.yml'
DEADLINE = 4 * 3600  # an archive's own build and its queue
PAUSE = 30
GRACE = 120  # both workflows of one event are created within this


def recipe() -> str:
    """What built the archives, the same for every run of one tree."""
    if missing := [name for name in INPUTS if not (ROOT / name).is_file()]:
        raise SystemExit(
            f'crysta-archives: the checkout lacks {", ".join(missing)}, which the recipe reads'
        )
    digest = hashlib.sha256()
    workflow = workflow_recipe((ROOT / WORKFLOW_FILE).read_bytes())
    digest.update(WORKFLOW_FILE.encode() + b'\0' + workflow + b'\0')
    packages = locked_packages((ROOT / LOCK).read_text(encoding='utf-8'))
    digest.update(LOCK.encode() + b'\0' + packages + b'\0')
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


def found(repo: str, name: str, head: str) -> tuple[str, str]:
    """The run holding this index and the run that built its archive, or two empty strings."""
    # Waits while the pin's own run may still make it.
    started = time.monotonic()
    while True:
        # The runs are read first: one that ends between the two reads has indexed its archive.
        going = producing(repo, head)
        listed = json.loads(gh('api', f'repos/{repo}/actions/artifacts?name={name}&per_page=100'))
        run, made = trusted(repo, listed.get('artifacts') or [], name)
        if run:
            return run, made
        waited = time.monotonic() - started
        if waited > DEADLINE or (not going and waited > GRACE):
            return '', ''
        time.sleep(PAUSE)


def take(repo: str, sha: str, platform: str, archives: Path, made: str, head: str) -> None:
    """One platform's archive, with the record that names its build, or a refusal."""
    name = index_name(platform, sha, made)
    run, producer = found(repo, name, head)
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
    record += ['--producer', producer]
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
