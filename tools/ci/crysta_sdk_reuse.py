# SPDX-License-Identifier: BSD-3-Clause
"""Find a Crysta SDK archive or checked compiler-cache backup by artifact name.

A cache is read only from its own branch and the base branch, so a pull request into main cannot
see the SDK a dev run built for the same crysta commit. Each SDK build therefore also uploads a
small index artifact named for the platform, commit and recipe; this finds the newest unexpired
one.

The compiler-cache backup uses the same lookup, restricted to the repository's dev branch.

    python3 tools/ci/crysta_sdk_reuse.py --repo OWNER/NAME --name ARTIFACT [--branch BRANCH]
        prints `run=<id>` (empty when no run has one) for $GITHUB_OUTPUT
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from urllib.parse import quote


def belongs_to_branch(run: dict, branch: str) -> bool:
    """Require the named branch in the artifact's own repository."""
    repo = run.get('repository_id')
    return (
        type(repo) is int
        and run.get('head_repository_id') == repo
        and run.get('head_branch') == branch
    )


def newest_run(artifacts: list[dict], name: str, *, branch: str = '') -> str:
    """The run of the newest unexpired artifact with exactly this name, or ''."""
    found = [
        a
        for a in artifacts
        if a.get('name') == name
        and a.get('expired') is False
        and isinstance((a.get('workflow_run') or {}).get('id'), int)
        and (not branch or belongs_to_branch(a['workflow_run'], branch))
    ]
    if not found:
        return ''
    return str(max(found, key=lambda a: a.get('created_at') or '')['workflow_run']['id'])


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--repo', required=True)
    parser.add_argument('--name', required=True)
    parser.add_argument('--branch', default='')
    args = parser.parse_args()
    path = f'repos/{args.repo}/actions/artifacts?name={quote(args.name)}&per_page=100'
    read = subprocess.run(['gh', 'api', path], capture_output=True, text=True, check=False)
    if read.returncode:
        # Not knowing is a build, never a failure: the SDK is then built as before.
        print(
            f'crysta-sdk-reuse: cannot list artifacts: {read.stderr.strip()[:200]}',
            file=sys.stderr,
        )
        print('run=')
        return 0
    run = newest_run(json.loads(read.stdout).get('artifacts') or [], args.name, branch=args.branch)
    print(f'crysta-sdk-reuse: {args.name}: {"run " + run if run else "none"}', file=sys.stderr)
    print(f'run={run}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
