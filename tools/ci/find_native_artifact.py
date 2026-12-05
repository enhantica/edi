# SPDX-License-Identifier: BSD-3-Clause
"""Find a qualified native or app producer for the exact checkout."""

from __future__ import annotations

import argparse
import json
import operator
import os
import subprocess
from pathlib import Path
from urllib.parse import urlencode

APP_LINT = 'The app producer passed QML lint'


def api(path: str) -> list[dict]:
    """Read every page; an API failure is not proof that no artifact exists."""
    result = subprocess.run(
        ['gh', 'api', '--paginate', '--slurp', path], check=True, capture_output=True, text=True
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


def find_app(repository: str, sha: str, platform: str) -> tuple[str, str, str]:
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
        if str(ident) == current_run:
            latest = min(latest, int(current_attempt) - 1) if current_attempt.isdecimal() else 0
        if latest < 1:
            continue
        pages = api(f'repos/{repository}/actions/runs/{ident}/artifacts?per_page=100')
        artifacts = [
            item['name'] for page in pages for item in page['artifacts'] if not item['expired']
        ]
        for attempt in range(latest, 0, -1):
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


def main() -> None:
    """Select only the checked-out commit and publish the optional producer run to Actions."""
    sha = subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', choices=['Linux', 'macOS', 'Windows'])
    args = parser.parse_args()
    repository = os.environ['GITHUB_REPOSITORY']
    if args.app:
        run, attempt, artifact = find_app(repository, sha, args.app)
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
