# SPDX-License-Identifier: BSD-3-Clause
"""Name the artifact a producer job's latest execution kept in a run.

    python3 tools/ci/run_artifact.py NAME JOB [RUN]

RUN is this run when not given. A NAME ending in '-' is a prefix: producers name such artifacts
NAME<attempt>, and when failed jobs run again a producer that passed keeps its earlier execution,
so a consumer cannot name the artifact by its own attempt. The artifact that counts is the one
JOB's latest execution kept: NAME<attempt of that execution>, or for a whole NAME one created
during it. An older upload never stands in for it, so a producer that ran again and kept nothing
fails here.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
from datetime import datetime, timedelta

SLACK = timedelta(seconds=5)


def pages(path: str) -> list[dict]:
    done = subprocess.run(
        ['gh', 'api', '--paginate', '--slurp', path],
        check=True,
        capture_output=True,
        encoding='utf-8',
    )
    return json.loads(done.stdout)


def when(text: str | None) -> datetime | None:
    return datetime.fromisoformat(text) if text else None


def chosen(name: str, job: str, jobs: list[dict], artifacts: list[dict]) -> tuple[str, str]:
    """The artifact name of the job's latest execution, or '' and why not."""
    mine = [j for j in jobs if j.get('name') == job]
    if not mine:
        return '', f'the run has no job {job!r}'
    attempt = max(int(j.get('run_attempt') or 1) for j in mine)
    latest = [j for j in mine if int(j.get('run_attempt') or 1) == attempt]
    if len(latest) != 1 or latest[0].get('conclusion') != 'success':
        return '', f'{job!r} attempt {attempt} did not pass once'
    want = f'{name}{attempt}' if name.endswith('-') else name
    began, ended = when(latest[0].get('started_at')), when(latest[0].get('completed_at'))
    kept = [
        a
        for a in artifacts
        if a.get('name') == want
        and not a.get('expired')
        and (
            name.endswith('-')
            or (began and ended and began - SLACK <= when(a.get('created_at')) <= ended + SLACK)
        )
    ]
    if len(kept) != 1:
        return '', f'{job!r} attempt {attempt} kept no {want}'
    return want, ''


def main() -> int:
    if len(sys.argv) not in {3, 4}:
        print(__doc__, file=sys.stderr)
        return 2
    name, job = sys.argv[1:3]
    number = sys.argv[3] if len(sys.argv) == 4 else os.environ['GITHUB_RUN_ID']
    run = f'repos/{os.environ["GITHUB_REPOSITORY"]}/actions/runs/{number}'
    jobs = [j for page in pages(f'{run}/jobs?filter=all&per_page=100') for j in page['jobs']]
    artifacts = [a for page in pages(f'{run}/artifacts?per_page=100') for a in page['artifacts']]
    want, why = chosen(name, job, jobs, artifacts)
    if not want:
        print(f'run-artifact: run {number}: {why}', file=sys.stderr)
        return 1
    print(want)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
