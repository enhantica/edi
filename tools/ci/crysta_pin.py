# SPDX-License-Identifier: BSD-3-Clause
"""What crysta-pin.yml still has to build and test for a crysta commit (edi ADR-0147).

python3 tools/ci/crysta_pin.py state --sha SHA --set linux|full [--again] [--changed [--base SHA]]
    prints `run=` for $GITHUB_OUTPUT. A commit is tested once: a run that finds
    its qualification names the run that made it, and one that finds another run testing the
    commit waits for that run. One that finds a red result no repeat can change names that run
    and its failed jobs, and fails. --again tests it whatever is found. --changed, for a pin this
    change makes, takes a qualification only where both compile jobs of the qualifying run, by
    their latest executions, checked the change from the crysta commit --base names (the base's
    pin), or the whole commit.
python3 tools/ci/crysta_pin.py side
    prints the digest of edi's files that decide the result of crysta's Python parts
python3 tools/ci/crysta_pin.py machine --sha SHA
    prints `run=true` when this machine has AVX-512 and no earlier job of the run tested it
python3 tools/ci/crysta_pin.py existing --sha SHA --event EVENT [--asked SHA] [--base COMMIT]
    prints `existing=true` when the commit was already pinned before this change, or named by hand:
    such a commit can be older than a check crysta.yml has, which then says so and passes; and
    `base=` the crysta commit the base pins, empty when none is

Archives that are gone or were made by another recipe count as not tested, so the results always
belong to the archives edi takes.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from crysta_archives import DEADLINE, PAUSE, gh, recipe
from crysta_parts import (
    CAPABLE,
    PART,
    RECORD,
    SHARDS,
    api,
    choose,
    latest,
    stored_by,
    unpack,
    uploads,
)
from crysta_sdk import COMPILED, NATIVE, RefusedError, pinned
from crysta_sdk_reuse import index_name, listed, trusted

QUALIFIED = 'crysta-qualification-{set}-{sha}'
QUALIFYING = 'qualification · {set} · {sha}'  # the job that stores it
TESTING = 'crysta-testing-{set}-{sha}'
MACHINE = 'crysta-avx512-{sha}'
# What crysta.yml's compile jobs store: what they did (`checked` or `nothing` to compile, or
# `skipped`) with the change from a crysta commit or `all`.
CHECKED = 'crysta-portable-{result}-{compiler}-{sha}-from-{base}'
# Each compiler and the platform its job is named for.
COMPILERS = {'Clang': 'Linux', 'MSVC': 'Windows'}
COMPILE = 'crysta / compile · {platform}'  # each compile job, as the caller's run names it
FLAG = 'avx512f'  # what crysta's own dispatcher asks the CPU for
ROOT = Path(__file__).resolve().parents[2]
# What edi brings to crysta's Python parts, the only jobs whose red is taken over. A changed file
# here may change that red, so the commit is tested again.
SIDE = (
    '.github/workflows/crysta*.yml',
    '.github/actions/**/*',
    'tools/ci/crysta*',
    'tools/ci/ccache_entries.py',
    'tools/ci/ci-shards.json',
    'tools/ci/ci_shard.py',
    'tools/ci/installer_content.py',
    'tools/ci/known_reds.py',
    'tools/ci/matrix_jobs.py',
    'tools/ci/pixi-launcher.sh',
    'tools/ci/public_log.py',
    'tools/ci/source_lists.py',
    'tools/ci/source_publishers.py',
    'tools/ci/stored_source.py',
)


def artifacts(repo: str, name: str) -> list[dict]:
    listed = gh('api', f'repos/{repo}/actions/artifacts?name={name}&per_page=100')
    return json.loads(listed).get('artifacts') or []


def of(repo: str, pattern: str, sha: str, asked: str) -> tuple[int, int] | None:
    """The run and attempt that qualified the commit; the full set holds the Linux one.

    A qualification counts by the qualification job's latest execution in its run, which must have
    passed and whose own log names the artifact's upload: one an earlier attempt left behind does
    not count once a later attempt failed, while a job a partial rerun carried still does.
    """
    for name in dict.fromkeys((asked, 'full')):
        title = pattern.format(set=name, sha=sha)
        for artifact in listed(artifacts(repo, title), title):
            run = artifact['workflow_run']['id']
            jobs = latest(
                api(f'repos/{repo}/actions/runs/{run}/jobs?filter=all&per_page=100', 'jobs')
            )
            job = jobs.get(QUALIFYING.format(set=name, sha=sha))
            passed = job is not None and job.get('conclusion') == 'success'
            if passed and uploads(repo, job).get(artifact.get('id')) == title:
                return run, job['run_attempt']
    return None


def testing(repo: str, sha: str, asked: str, own: int) -> int | None:
    """Another run that is testing this commit now.

    Two runs started again both hold a record of their first attempt; the one with the lower ID
    does not wait for the other.
    """
    for name in dict.fromkeys((asked, 'full')):
        title = TESTING.format(set=name, sha=sha)
        kept = [a for a in artifacts(repo, title) if not a.get('expired')]
        runs = [(artifact.get('workflow_run') or {}).get('id') for artifact in kept]
        for run in runs:
            if not run or run == own or (own in runs and own < run):
                continue
            if json.loads(gh('api', f'repos/{repo}/actions/runs/{run}'))['status'] != 'completed':
                return run
    return None


def checked(repo: str, sha: str, base: str, run: int) -> bool:
    """Whether both compile jobs of this run checked the change, from its base or the whole commit.

    Each compiler counts by its latest execution across the run's attempts, which must have passed
    and whose own log names the record's upload: a record an earlier attempt left behind does not
    count once a later attempt of the job failed. Nothing to compile counts for its own base only.
    """
    accepted = [('checked', b) for b in ([base, 'all'] if base else ['all'])]
    accepted += [('nothing', base)] if base else []
    jobs = latest(api(f'repos/{repo}/actions/runs/{run}/jobs?filter=all&per_page=100', 'jobs'))
    stored = api(f'repos/{repo}/actions/runs/{run}/artifacts?per_page=100', 'artifacts')
    for compiler, platform in COMPILERS.items():
        job = jobs.get(COMPILE.format(platform=platform))
        if not job or job.get('conclusion') != 'success':
            return False
        logged = uploads(repo, job)
        names = (CHECKED.format(result=r, compiler=compiler, sha=sha, base=b) for r, b in accepted)
        if not any(stored_by(logged, stored, name) for name in names):
            return False
    return True


def side() -> str:
    """The digest of edi's files that decide the result of crysta's Python parts."""
    digest = hashlib.sha256()
    for pattern in SIDE:
        files = sorted(path for path in ROOT.glob(pattern) if path.is_file())
        if not files:
            raise SystemExit(f'crysta-pin: no file matches {pattern}')
        for path in files:
            digest.update(str(path.relative_to(ROOT)).encode() + b'\0' + path.read_bytes() + b'\0')
    return digest.hexdigest()


def rows(repo: str, artifact: dict) -> list[str]:
    """The lines of an artifact's only file; none when it holds another number of files."""
    with tempfile.TemporaryDirectory() as folder:
        unpack(repo, artifact, Path(folder))
        files = [path for path in Path(folder).rglob('*') if path.is_file()]
        return files[0].read_text(encoding='utf-8').splitlines() if len(files) == 1 else []


def finished(repo: str, artifact: dict) -> bool:
    """Whether a part ran all its tests and one failed that is no known red.

    A part that crashed stored only the tests before the crash, and one whose tests passed can have
    failed in another step.
    """
    try:
        ended = [json.loads(row) for row in rows(repo, artifact)]
    except ValueError:  # the crash cut a line
        return False
    return any(
        isinstance(row, dict)
        and row.get('session') == 'coverage-saved'
        and row.get('status') == 1
        and row.get('known_only') is not True
        for row in ended
    )


def red(repo: str, sha: str, asked: str, own: int) -> tuple[int, list[dict]] | None:
    """The run that tested the commit and found it red for good, and its failed jobs.

    Its qualification job failed, every job ended, only Python parts failed and each part stored
    its record. At least one part that ran all its tests failed, so a repeat ends red as well; on
    the Linux set not a nightly part, which does not decide that set's result. The run used the
    same files of edi, which its own record names.
    """
    title = TESTING.format(set=asked, sha=sha)
    judge = QUALIFYING.format(set=asked, sha=sha)
    counts = json.loads(SHARDS.read_text(encoding='utf-8'))['crysta_python_full']['Linux']
    names = [(g, k, n) for g, n in counts.items() for k in range(1, n + 1)]
    parts = {PART.format(group=g, k=k, n=n): RECORD.format(group=g, k=k, n=n) for g, k, n in names}
    for artifact in listed(artifacts(repo, title), title):
        run = artifact['workflow_run']['id']
        if run == own or rows(repo, artifact) != [sha, side()]:
            continue
        jobs = latest(api(f'repos/{repo}/actions/runs/{run}/jobs?filter=all&per_page=100', 'jobs'))
        if (jobs.pop(judge, None) or {}).get('conclusion') != 'failure':
            continue
        failed = {
            n: j for n, j in jobs.items() if j.get('conclusion') not in {'success', 'skipped'}
        }
        if any(n not in parts or j.get('conclusion') != 'failure' for n, j in failed.items()):
            continue
        stored = api(f'repos/{repo}/actions/runs/{run}/artifacts?per_page=100', 'artifacts')
        records, aside, problems = choose(
            jobs, stored, counts, lambda job: uploads(repo, job), linux_set=asked == 'linux'
        )
        decisive = [name for name in failed if parts[name] not in aside]
        if len(problems) != len(
            decisive
        ):  # besides the red parts, one is missing or has no record
            continue
        if any(finished(repo, records[parts[name]]) for name in decisive):
            return run, [failed[name] for name in decisive]
    return None


def state(
    repo: str, sha: str, asked: str, *, again: bool, changed: bool = False, base: str = ''
) -> str:
    """Whether this run builds and tests the commit: `true`, `false`, or `red` as it was before."""
    platforms = ('linux-64',) if asked == 'linux' else (*NATIVE, *COMPILED)
    own, started = int(os.environ['GITHUB_RUN_ID']), time.monotonic()
    while True:
        # Another run is read first: one that ends between the two reads has stored its result.
        other = None if again else testing(repo, sha, asked, own)
        done = None if again else of(repo, QUALIFIED, sha, asked)
        if done or not other or time.monotonic() - started > DEADLINE:
            break
        print(f'crysta-pin: run {other} is testing crysta {sha}', file=sys.stderr)
        time.sleep(PAUSE)
    made = recipe()
    names = [index_name(platform, sha, made) for platform in platforms]
    missing = [name for name in names if not trusted(repo, artifacts(repo, name), name)[0]]
    if not (again or done or missing) and (before := red(repo, sha, asked, own)):
        link = f'https://github.com/{repo}/actions/runs/{before[0]}'
        print(
            f'::error::crysta {sha} is red: {link} tested it with the same checks', file=sys.stderr
        )
        for job in before[1]:
            print(f'crysta-pin: {job["name"]} failed: {job.get("html_url")}', file=sys.stderr)
        print('crysta-pin: to test it again, start this workflow with `again`', file=sys.stderr)
        return 'red'
    if done and changed and not checked(repo, sha, base, done[0]):
        print(
            f'crysta-pin: crysta {sha} was qualified without the compile checks', file=sys.stderr
        )
        done = None
    if done and not missing:
        # Whoever asks for the jobs' results finds their run here.
        run = f'run={done[0]}/{done[1]}'
        print(f'crysta-ci qualified sha={sha} set={asked} {run}', file=sys.stderr)
    return str(bool(missing) or not done).lower()


def machine(repo: str, sha: str, cpuinfo: Path = Path('/proc/cpuinfo')) -> bool:
    """Whether this job is the one that runs the tests that need AVX-512.

    An earlier job's record counts by the job's latest execution: a failed job that is run again
    must not take its own old record for a result and pass without a test.
    """
    name, own = MACHINE.format(sha=sha), int(os.environ['GITHUB_RUN_ID'])
    kept = [a for a in artifacts(repo, name) if (a.get('workflow_run') or {}).get('id') == own]
    jobs = (
        api(f'repos/{repo}/actions/runs/{own}/jobs?filter=all&per_page=100', 'jobs')
        if kept
        else []
    )
    earlier = [
        job
        for title, job in latest(jobs).items()
        if title.startswith(CAPABLE[0]) and job.get('status') == 'completed'
    ]
    if any(stored_by(uploads(repo, job), kept, name) for job in earlier):
        print('crysta-pin: an earlier job of this run has tested it', file=sys.stderr)
        return False
    lines = cpuinfo.read_text(encoding='utf-8').splitlines()
    flags = next((line.split(':')[1].split() for line in lines if line.startswith('flags')), [])
    print(f'crysta-pin: this machine has{"" if FLAG in flags else " no"} AVX-512', file=sys.stderr)
    return FLAG in flags


def base_pin(base: str) -> str:
    """The crysta commit an edi commit pins, read as the SDK reads it; empty when none is."""
    if not base:
        return ''
    shown = subprocess.run(
        ['git', 'show', f'{base}:pixi.toml'], capture_output=True, text=True, check=False
    )
    try:
        return pinned(shown.stdout)
    except (RefusedError, ValueError):
        return ''


def existing(sha: str, event: str, asked: str, base: str) -> bool:
    """Whether the commit is not this change's: named by hand, or pinned by the base already."""
    if asked or event not in {'pull_request', 'push'}:
        return True
    return base_pin(base) == sha


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    asked = sub.add_parser('state')
    asked.add_argument('--set', choices=('linux', 'full'), required=True)
    asked.add_argument('--again', action='store_true')
    asked.add_argument('--changed', action='store_true')
    asked.add_argument(
        '--base', default='', help='with --changed: the crysta commit the base pins'
    )
    before = sub.add_parser('existing')
    before.add_argument('--event', required=True)
    before.add_argument('--asked', default='')
    before.add_argument('--base', default='')
    sub.add_parser('side')
    for command in (asked, sub.add_parser('machine'), before):
        command.add_argument('--sha', required=True)
    args = parser.parse_args()
    if args.command == 'existing':
        found = existing(args.sha, args.event, args.asked, args.base)
        print(f'existing={str(found).lower()}')
        print(f'base={base_pin(args.base)}')
        return 0
    if args.command == 'side':
        print(side())
        return 0
    repo = os.environ['GITHUB_REPOSITORY']
    if args.command == 'machine':
        print(f'run={str(machine(repo, args.sha)).lower()}')
        return 0
    run = state(repo, args.sha, args.set, again=args.again, changed=args.changed, base=args.base)
    if run == 'red':
        return 1
    print(f'run={run}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
