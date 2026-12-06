# SPDX-License-Identifier: BSD-3-Clause
"""Find a qualified native or app producer for the exact checkout."""

from __future__ import annotations

import argparse
import json
import operator
import os
import re
import subprocess
from pathlib import Path
from urllib.parse import urlencode

DEV_FULL_TITLES = {'Tests full dev', 'Tests scheduled dev', 'Tests release'}
APP_LINT = 'The app producer passed QML lint'


def api(path: str) -> list[dict]:
    """Read every page; an API failure is not proof that no artifact exists."""
    result = subprocess.run(
        ['gh', 'api', '--paginate', '--slurp', path],
        check=True,
        capture_output=True,
        encoding='utf-8',
    )
    return json.loads(result.stdout)


def find(repository: str, sha: str, platform: str) -> str:
    """Return the newest completed matching producer, or empty when none has an archive."""
    runs = []
    query = urlencode({'head_sha': sha, 'status': 'completed', 'per_page': 100})
    for workflow in ('ci.yml', 'installers.yml'):
        for page in api(f'repos/{repository}/actions/workflows/{workflow}/runs?{query}'):
            runs.extend(
                run
                for run in page['workflow_runs']
                if run['head_sha'] == sha
                and run['status'] == 'completed'
                and run['head_repository']['full_name'] == repository
            )
    for run in sorted(runs, key=operator.itemgetter('id'), reverse=True):
        for page in api(f'repos/{repository}/actions/runs/{run["id"]}/artifacts?per_page=100'):
            for artifact in page['artifacts']:
                if artifact['name'] == f'edi-native-{platform}' and not artifact['expired']:
                    return str(run['id'])
    return ''


def find_app(
    repository: str, sha: str, platform: str, *, producer: tuple[int, int] | None = None
) -> tuple[str, str, str]:
    """Find a completed app producer job without waiting for its test shards."""
    current_run = os.environ.get('GITHUB_RUN_ID')
    current_attempt = os.environ.get('GITHUB_RUN_ATTEMPT', '')
    query = urlencode({'head_sha': sha, 'per_page': 100})
    pages = api(f'repos/{repository}/actions/workflows/ci.yml/runs?{query}')
    runs = [
        run
        for page in pages
        for run in page['workflow_runs']
        if run['head_sha'] == sha
        and (run.get('head_repository') or {}).get('full_name') == repository
    ]
    for run in sorted(runs, key=operator.itemgetter('id'), reverse=True):
        ident, latest = run['id'], run['run_attempt']
        dev_producer = run.get('head_branch') == 'dev' and (
            run.get('event') == 'push'
            or (
                run.get('event') == 'workflow_dispatch'
                and run.get('display_title') in DEV_FULL_TITLES
            )
        )
        if producer and (
            ident != producer[0]
            or str(ident) == current_run
            or not dev_producer
            or producer[1] > latest
        ):
            continue
        if str(ident) == current_run:
            latest = min(latest, int(current_attempt) - 1) if current_attempt.isdecimal() else 0
        if latest < 1:
            continue
        pages = api(f'repos/{repository}/actions/runs/{ident}/artifacts?per_page=100')
        artifacts = [
            item['name'] for page in pages for item in page['artifacts'] if not item['expired']
        ]
        attempts = (producer[1],) if producer else range(latest, 0, -1)
        for attempt in attempts:
            name = f'edi-app-test-{platform}-{attempt}'
            if artifacts.count(name) != 1:
                continue
            if approved_app_job(repository, sha, platform, ident, attempt):
                return str(ident), str(attempt), name
    return '', '', ''


def approved_app_job(repository: str, sha: str, platform: str, run: int, attempt: int) -> bool:
    pages = api(f'repos/{repository}/actions/runs/{run}/attempts/{attempt}/jobs?per_page=100')
    matches = [
        job for page in pages for job in page['jobs'] if job['name'] == f'build · {platform}'
    ]
    if len(matches) != 1:
        return False
    job = matches[0]
    identity = (job.get('head_sha'), job.get('run_id'), job.get('run_attempt'))
    outcome = (job.get('status'), job.get('conclusion'))
    if identity != (sha, run, attempt) or outcome != ('completed', 'success'):
        return False
    lint = [step['conclusion'] for step in job.get('steps') or [] if step['name'] == APP_LINT]
    return platform == 'Windows' or lint == ['success']


def run_attempt(value: str) -> tuple[int, int]:
    match = re.fullmatch(r'([1-9][0-9]*)/([1-9][0-9]*)', value)
    if not match:
        raise argparse.ArgumentTypeError('expected a producer run and attempt as RUN/ATTEMPT')
    return int(match[1]), int(match[2])


def main() -> None:
    """Select only the checked-out commit and publish the optional producer run to Actions."""
    sha = subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', choices=['Linux', 'macOS', 'Windows'])
    parser.add_argument('--from-run', metavar='RUN/ATTEMPT', type=run_attempt)
    args = parser.parse_args()
    if args.from_run and not args.app:
        parser.error('--from-run requires --app')
    repository = os.environ['GITHUB_REPOSITORY']
    if args.app:
        run, attempt, artifact = find_app(repository, sha, args.app, producer=args.from_run)
        if args.from_run and not run:
            raise SystemExit(f'No qualified {args.app} artifact in that dev run attempt at {sha}')
        with Path(os.environ['GITHUB_OUTPUT']).open('a', encoding='utf-8') as output:
            print(f'run-id={run}\nattempt={attempt}\nartifact={artifact}', file=output)
        print(f'App build at {sha}: reuse {run}/{attempt}' if run else 'No matching app build')
        return
    run = find(repository, sha, 'linux-64')
    with Path(os.environ['GITHUB_OUTPUT']).open('a', encoding='utf-8') as output:
        output.write(f'run-id={run}\n')
    print(
        f'Native documentation build: reuse run {run}'
        if run
        else 'No matching native artifact; build locally'
    )


if __name__ == '__main__':
    main()
