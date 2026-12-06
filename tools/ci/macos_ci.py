# SPDX-License-Identifier: BSD-3-Clause
"""Plan macOS checks from completed attempts at known Git input trees."""

from __future__ import annotations

import json
import os
import sys
import urllib.request
from pathlib import Path

from crysta_inputs import COMMIT, RefusedError, git, known, object_ids

HERE = Path(__file__).resolve().parent
WORKFLOW = '.github/workflows/ci.yml'
ACTIONS = 'actions/workflows/ci.yml/runs'
ACTIVE = {'queued', 'requested', 'waiting', 'pending', 'in_progress'}


def api(repo: str, token: str, path: str) -> dict:
    """Read the repository's Actions metadata with its per-run token."""
    request = urllib.request.Request(
        f'https://api.github.com/repos/{repo}/{path}',
        headers={'Authorization': f'Bearer {token}', 'Accept': 'application/vnd.github+json'},
    )
    with urllib.request.urlopen(request, timeout=12) as response:  # noqa: S310
        return json.load(response)


def qualified(jobs: list[dict], required: dict[str, list[str]], run: dict) -> bool:
    """Require the named checks to have run, even when the containing report was red."""
    for name, steps in required.items():
        matches = [job for job in jobs if job.get('name') == name]
        if len(matches) != 1:
            return False
        job = matches[0]
        conclusions = {'success', 'failure'} if name == 'report · macOS' else {'success'}
        if (
            job.get('run_id') != run['id']
            or job.get('head_sha') != run['head_sha']
            or job.get('run_attempt') != run['run_attempt']
            or job.get('status') != 'completed'
            or job.get('conclusion') not in conclusions
        ):
            return False
        for step in steps:
            if [s.get('conclusion') for s in job.get('steps') or [] if s.get('name') == step] != [
                'success'
            ]:
                return False
    return True


def same_inputs(base: str, head: str, paths: list[str]) -> bool:
    """An unavailable base or a history rewrite makes the checks due."""
    return (
        COMMIT.fullmatch(base) is not None
        and known(base)
        and git('merge-base', '--is-ancestor', base, head).returncode == 0
        and object_ids(base, paths) == object_ids(head, paths)
    )


def jobs_for(repo: str, token: str, run: dict) -> list[dict]:
    """Get the named attempt, never a mix of failed and re-run jobs."""
    url = f'actions/runs/{run["id"]}/attempts/{run["run_attempt"]}/jobs'
    jobs = []
    for page in range(1, 4):
        body = api(repo, token, f'{url}?per_page=100&page={page}')
        jobs.extend(body['jobs'])
        if len(jobs) == body['total_count']:
            return jobs
    return []


def earlier(run: dict, current: dict) -> bool:
    """Bind reuse to an attempt that completed before the new run."""
    return run['id'] != current['id'] and '' < run.get('updated_at', '') <= current['created_at']


def reusable(repo: str, token: str, head: str, spec: dict, current: dict) -> dict[str, dict]:
    """Look back at recent dev attempts for each group's last observed pass."""
    passed = {}
    groups = spec['groups']
    for page in range(1, 11):
        query = f'{ACTIONS}?branch=dev&event=push&status=completed&per_page=100&page={page}'
        runs = api(repo, token, query)
        for run in runs['workflow_runs']:
            if run.get('path') != WORKFLOW or not earlier(run, current):
                continue
            base = run['head_sha']
            possible = {
                group: rule
                for group, rule in groups.items()
                if group not in passed and same_inputs(base, head, spec['common'] + rule['paths'])
            }
            if not possible:
                continue
            jobs = jobs_for(repo, token, run)
            passed.update(
                (group, run)
                for group, rule in possible.items()
                if qualified(jobs, rule['steps'], run)
            )
            if passed.keys() == groups.keys():
                return passed
        if runs['total_count'] <= page * 100:
            break
    return passed


def nightly_reason(repo: str, token: str, head: str, spec: dict, current: dict) -> str:
    """Return a stand-down reason, or '' when the scheduled run is due."""
    for state in sorted(ACTIVE):
        runs = api(repo, token, f'{ACTIONS}?branch=dev&status={state}&per_page=1')
        if runs['total_count']:
            return 'dev-active'
    title = current['display_title']
    for page in range(1, 11):
        runs = api(
            repo,
            token,
            f'{ACTIONS}?branch=main&event=schedule&status=success&per_page=100&page={page}',
        )
        for run in runs['workflow_runs']:
            if (
                run.get('path') != WORKFLOW
                or run.get('display_title') != title
                or not earlier(run, current)
            ):
                continue
            base = run['head_sha']
            if not COMMIT.fullmatch(base) or not known(base):
                continue
            same_tree = (
                git('rev-parse', f'{base}^{{tree}}').stdout
                == git('rev-parse', f'{head}^{{tree}}').stdout
            )
            jobs = jobs_for(repo, token, run)
            if qualified(jobs, spec['nightly_steps'], run):
                return f'unchanged {run["id"]}/{run["run_attempt"]} {base}' if same_tree else ''
        if runs['total_count'] <= page * 100:
            break
    return ''


def plan(repo: str, token: str, event: str, ref: str, head: str, spec: dict) -> tuple[dict, str]:
    """Ordinary pushes can reuse groups, and main schedules can defer."""
    if (event, ref) not in {('push', 'refs/heads/dev'), ('schedule', 'refs/heads/main')}:
        return {}, ''
    current = api(repo, token, f'actions/runs/{os.environ["GITHUB_RUN_ID"]}')
    if event == 'push':
        return reusable(repo, token, head, spec, current), ''
    return {}, nightly_reason(repo, token, head, spec, current)


def main() -> int:
    """Emit the plan and machine-readable receipts for the report."""
    repo, token = os.environ['GITHUB_REPOSITORY'], os.environ['GH_TOKEN']
    event, ref, head = (os.environ[f'GITHUB_{value}'] for value in ('EVENT_NAME', 'REF', 'SHA'))
    spec = json.loads((HERE / 'macos-ci.json').read_text(encoding='utf-8'))
    skipped: dict[str, dict] = {}
    reason = ''
    try:
        skipped, reason = plan(repo, token, event, ref, head, spec)
    except (OSError, ValueError, KeyError, RefusedError) as error:
        print(f'macOS planning metadata unavailable: {error}', file=sys.stderr)
        if event == 'schedule':
            raise SystemExit(
                'Cannot check whether a dev Tests run needs the macOS runners'
            ) from error

    test = 'app' not in skipped
    static = 'static' not in skipped
    # Checks that run need a native build artifact from this run.
    build = 'build' not in skipped or test or static
    print(f'nightly_run={str(not reason).lower()}')
    if reason:
        print(f'nightly_reason={reason}')
    for group, due in (('build', build), ('app', test), ('static', static)):
        print(f'{group}={str(due).lower()}')
        if not due:
            run = skipped[group]
            print(f'{group}_reuse={run["id"]}/{run["run_attempt"]} {run["head_sha"]}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
