# SPDX-License-Identifier: BSD-3-Clause
"""Keep the newest cache of each kind dev and each next-* branch saved, and delete the older ones.

    prune_caches.py --repo OWNER/NAME [--dry-run]

GitHub keeps 10 GB of caches for the whole repository and drops the least recently used first.
Every dev run saves a new Linux cache, so old copies of it pushed out the macOS and Windows caches,
which only the nightly run renews. A kind is a key without its run, commit and content ids. Caches
of other refs are left to GitHub. Above the limit the next-* branches' caches go, oldest first, so
dev's stay. The total left is printed, with a warning above the limit.
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
from operator import itemgetter

REF = 'refs/heads/dev'
NEXT = 'refs/heads/next-'
# A pull request run saved under the workflow dev had before it saved nothing on pull requests.
PULL = 'refs/pull/'
LIMIT = 9_000_000_000
# A run's id with its attempt, then a commit or content id.
RUN = re.compile(r'-\d{9,}(?:-\d+)?(?=-|$)')
IDENTITY = re.compile(r'-[0-9a-f]{12,64}(?=-|$)')


def kind(key: str) -> str:
    """What a cache holds and for which platform, whichever run saved it."""
    return IDENTITY.sub('', RUN.sub('', key))


def superseded(caches: list[dict]) -> list[dict]:
    """The caches that a newer one of the same kind and branch, or pull request, replaces."""
    newest: dict[tuple[str, str], dict] = {}
    older = []
    for cache in sorted(caches, key=itemgetter('created_at', 'id')):
        if cache['ref'] != REF and not cache['ref'].startswith((NEXT, PULL)):
            continue
        if before := newest.get((cache['ref'], kind(cache['key']))):
            older.append(before)
        newest[cache['ref'], kind(cache['key'])] = cache
    return older


def over_limit(caches: list[dict]) -> list[dict]:
    """The caches to drop until the rest fit: pull requests', then next-*'s, oldest first."""
    total = sum(cache['size_in_bytes'] for cache in caches)
    drop = []
    for prefix in (PULL, NEXT):
        for cache in sorted(caches, key=itemgetter('last_accessed_at', 'id')):
            if total <= LIMIT:
                return drop
            if cache['ref'].startswith(prefix):
                drop.append(cache)
                total -= cache['size_in_bytes']
    return drop


def gh(*args: str) -> str:
    return subprocess.run(
        ['gh', 'api', *args], check=True, capture_output=True, text=True, timeout=120
    ).stdout


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', required=True)
    parser.add_argument('--dry-run', action='store_true')
    args = parser.parse_args()
    home = f'repos/{args.repo}/actions/caches'
    listed = gh('--paginate', f'{home}?per_page=100', '--jq', '.actions_caches[] | @json')
    caches = [json.loads(line) for line in listed.splitlines()]
    left = {cache['id']: cache for cache in caches}
    said = 'would delete' if args.dry_run else 'deleted'
    older = superseded(caches)
    kept = [cache for cache in caches if cache not in older]
    for cache in [*older, *over_limit(kept)]:
        if not args.dry_run:
            gh('--method', 'DELETE', f'{home}/{cache["id"]}')
        del left[cache['id']]
        print(f'{said} {cache["size_in_bytes"] / 1e6:.0f} MB {cache["key"]}')
    total = sum(cache['size_in_bytes'] for cache in left.values())
    print(f'caches left: {len(left)}, {total / 1e9:.1f} GB of the {LIMIT / 1e9:.0f} GB limit')
    if total > LIMIT:
        print("::warning::edi's caches are over their limit, so GitHub may drop one a build needs")


if __name__ == '__main__':
    main()
