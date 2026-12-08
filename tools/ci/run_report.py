# SPDX-License-Identifier: BSD-3-Clause
"""One table of every job and step of this CI run, and whether any of them failed.

    python3 tools/ci/run_report.py [--run ID] [--attempt N] [--summary FILE] [--advisory JOB ...]
                                   [--platform NAME] [--mode full|core]
                                   [--ran STEP [--app] [--test-shards JSON]]
                                   [--require-step STEP ...]

Reads the run's jobs from GitHub (GITHUB_TOKEN, GITHUB_REPOSITORY, GITHUB_RUN_ID and
GITHUB_RUN_ATTEMPT by default), writes a Markdown table to the job summary and prints the failures.
It exits 1 when any other job of the run failed, timed out or was cancelled, so the run's last job
names every red at once. An advisory job's red is listed but fails nothing. The report job itself
is still running and is left out by its name. The platform report reads its build, test and static
jobs (ADR-0121). The platform summary requires each planned stage and accepts skipped static
jobs in core-only mode. With --ran the script checks that a test step ran green in at least
one of the platform's jobs and red in none. A shard runs the step only when ci_shard.py gives
it the step. An --app step may be skipped everywhere when the build job says no app input
changed. --test-shards requires green in every planned test shard.
Repeat --require-step to require successful test-shard steps in the platform summary.
"""

from __future__ import annotations

import argparse
import json
import os
import sys
import urllib.request
from pathlib import Path

RED = {'failure', 'timed_out', 'cancelled', 'startup_failure', 'action_required'}
SELF = 'Report'
UNCHANGED = 'App inputs unchanged, so the app is not built or tested'
STAGES = ('build', 'test', 'static')


def on_platform(name: str, platform: str) -> bool:
    """Whether a job builds or checks the named platform."""
    parts = name.split(' · ')
    return len(parts) >= 2 and parts[0] in STAGES and parts[1] == platform


def jobs(repo: str, run: str, attempt: str, token: str) -> list[dict]:
    """Every job of one run attempt, called workflows' jobs included."""
    found: list[dict] = []
    page = 1
    while True:
        url = (
            f'https://api.github.com/repos/{repo}/actions/runs/{run}/attempts/{attempt}/jobs'
            f'?per_page=100&page={page}'
        )
        request = urllib.request.Request(
            url,
            headers={
                'Accept': 'application/vnd.github+json',
                'Authorization': f'Bearer {token}',
                'X-GitHub-Api-Version': '2022-11-28',
            },
        )
        with urllib.request.urlopen(request, timeout=60) as response:  # noqa: S310
            body = json.load(response)
        found.extend(body.get('jobs', []))
        if len(found) >= body.get('total_count', 0) or not body.get('jobs'):
            return found
        page += 1


def result(item: dict) -> str:
    """A job's or step's conclusion, or its status while it has none."""
    return item.get('conclusion') or item.get('status') or 'unknown'


def cell(text: str) -> str:
    """Text safe inside a Markdown table cell."""
    return text.replace('|', '\\|').replace('\n', ' ')


def report(
    found: list[dict], advisory: set[str], *, allowed_skips: set[str] | None = None
) -> tuple[list[str], list[str], list[str]]:
    """The table's lines, the red jobs and steps and the advisory reds, in the run's order."""
    lines = ['| Job | Step | Result |', '|---|---|---|']
    reds: list[str] = []
    advised: list[str] = []
    stages = set()
    for job in found:
        name = job.get('name', '?')
        if name == SELF:
            continue
        stage = name.partition(' · ')[0]
        stages.add(stage)
        outcome = result(job)
        unexpected_skip = (
            outcome == 'skipped' and allowed_skips is not None and stage not in allowed_skips
        )
        red = outcome in RED or unexpected_skip
        mark = ' ❌' if red else ''
        lines.append(f'| **{cell(name)}** | | {outcome}{mark} |')
        red_steps = []
        for step in job.get('steps') or []:
            step_outcome = result(step)
            step_mark = ' ❌' if step_outcome in RED else ''
            lines.append(f'| | {cell(step.get("name", "?"))} | {step_outcome}{step_mark} |')
            if step_outcome in RED:
                red_steps.append(step.get('name', '?'))
        if red:
            detail = ' (required by the plan)' if unexpected_skip else ''
            if red_steps:
                detail += f' ({"; ".join(red_steps)})'
            line = f'{name}: {outcome}{detail}'
            (advised if name in advisory else reds).append(line)
    if allowed_skips is not None:
        reds.extend(
            f'{stage}: no job found for the planned stage'
            for stage in STAGES
            if stage not in stages | allowed_skips
        )
    return lines, reds, advised


def ran(found: list[dict], step: str, *, app: bool, test_shards: tuple[str, ...] = ()) -> str:
    """Why a planned step did not run green on the platform, or '' when it did."""
    seen = [result(s) for job in found for s in job.get('steps') or [] if s.get('name') == step]
    unchanged = any(
        s.get('name') == UNCHANGED and result(s) == 'success'
        for job in found
        for s in job.get('steps') or []
    )
    if any(r in RED for r in seen):
        return f'{step!r} failed on a shard'
    if app and unchanged:
        return ''
    if test_shards:
        passed = {
            job['name']
            for job in found
            if any(
                s.get('name') == step and result(s) == 'success' for s in job.get('steps') or []
            )
        }
        missing = [shard for shard in test_shards if shard not in passed]
        return f'{step!r} did not pass on {", ".join(missing)}' if missing else ''
    if 'success' in seen:
        return ''
    return f'{step!r} ran green on no shard ({", ".join(seen) or "absent"})'


def summarize(
    found: list[dict],
    *,
    advisory: set[str],
    allowed_skips: set[str] | None,
    required_steps: list[str],
    summary: str,
) -> int:
    """Write the job summary and require successful execution of the planned steps."""
    lines, reds, advised = report(found, advisory, allowed_skips=allowed_skips)
    test_jobs = [job for job in found if job.get('name', '').startswith('test · ')]
    required_failures = []
    for step in required_steps:
        why = ran(test_jobs, step, app=False)
        if why:
            required_failures.append(why)
    heading = f'## {len(reds)} red jobs' if reds else '## Every job passed or was skipped'
    if required_failures:
        heading = f'## {len(reds)} red jobs and {len(required_failures)} failed or missing steps'
    notes = [
        *(f'- {red}' for red in reds),
        *(f'- Required step: {why}' for why in required_failures),
        *(f'- {red} (advisory)' for red in advised),
    ]
    text = '\n'.join([heading, '', *notes, '', *lines, ''])
    if summary:
        with Path(summary).open('a', encoding='utf-8') as target:
            target.write(text)
    for red in reds:
        print(f'red: {red}')
    for why in required_failures:
        print(f'required step: {why}')
    for red in advised:
        print(f'advisory red: {red}')
    print(f'run-report: {len(reds)} red jobs of {len(lines) - 2} table rows')
    return 1 if reds or required_failures else 0


def main() -> int:
    """Write the table and fail on any red job."""
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--run', default=os.environ.get('GITHUB_RUN_ID', ''))
    parser.add_argument('--attempt', default=os.environ.get('GITHUB_RUN_ATTEMPT', '1'))
    parser.add_argument('--summary', default=os.environ.get('GITHUB_STEP_SUMMARY', ''))
    parser.add_argument('--advisory', nargs='*', default=[], help='jobs whose red fails nothing')
    parser.add_argument('--platform', default='', help="only this platform's jobs")
    parser.add_argument('--mode', choices=('full', 'core'), help='platform plan (default: full)')
    parser.add_argument('--ran', default='', help='check that this test step ran green')
    parser.add_argument(
        '--require-step', action='append', default=[], help='require on a test shard'
    )
    parser.add_argument('--app', action='store_true', help='--ran: an app step')
    parser.add_argument('--test-shards', type=json.loads, help='--ran: the required matrix names')
    args = parser.parse_args()
    if args.mode is not None and (not args.platform or args.ran):
        parser.error('--mode requires a platform summary')
    if args.require_step and (not args.platform or args.ran):
        parser.error('--require-step requires a platform summary')
    if args.test_shards is not None and not (
        args.platform
        and args.ran
        and isinstance(args.test_shards, list)
        and args.test_shards
        and all(isinstance(name, str) for name in args.test_shards)
    ):
        parser.error('--test-shards requires --platform, --ran and a nonempty JSON string list')
    repo = os.environ.get('GITHUB_REPOSITORY', '')
    token = os.environ.get('GITHUB_TOKEN', '')
    if not (repo and args.run and token):
        print('run-report: needs GITHUB_REPOSITORY, a run id and GITHUB_TOKEN', file=sys.stderr)
        return 2
    if os.environ.get('EDI_FULL_REDS') == 'true' and not args.platform:
        if __package__:
            from .full_reds import LIST, read  # noqa: PLC0415
        else:
            from full_reds import LIST, read  # noqa: PLC0415

        count = len(read(LIST.read_text(encoding='utf-8')))
        text = f'Full dev failure baseline: {count} exact job/platform identities.'
        print(text)
        if args.summary:
            with Path(args.summary).open('a', encoding='utf-8') as target:
                target.write(f'{text} Accepted failures appear in their individual steps.\n\n')

    found = jobs(repo, args.run, args.attempt, token)
    if args.platform:
        found = [job for job in found if on_platform(job.get('name', ''), args.platform)]
    if args.ran:
        shards = tuple(f'test · {args.platform} · {name}' for name in args.test_shards or [])
        why = ran(found, args.ran, app=args.app, test_shards=shards)
        print(f'run-report: {why}' if why else f'run-report: {args.ran!r} ran green')
        return 1 if why else 0
    allowed_skips = None
    if args.platform:
        allowed_skips = {'static'} if args.mode == 'core' else set()
    return summarize(
        found,
        advisory=set(args.advisory),
        allowed_skips=allowed_skips,
        required_steps=args.require_step,
        summary=args.summary,
    )


if __name__ == '__main__':
    sys.exit(main())
