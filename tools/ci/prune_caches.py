# SPDX-License-Identifier: BSD-3-Clause
"""Keep the newest cache of each kind each branch and pull request saved; delete the others.

    prune_caches.py --repo OWNER/NAME [--ref REF] [--dry-run]

GitHub keeps 10 GB of caches for the whole repository and drops the least recently used first.
Every dev run saves a new Linux cache, so old copies of it pushed out the macOS and Windows caches,
which only the nightly run renews. A kind is a key without its run, commit and content ids. The
caches of a closed pull request or a deleted branch go too: no run can read them again. Above the
limit the pull requests' caches go, then those of other branches and of next-*, oldest first, so
dev's and main's stay. The total left is printed, with a warning above the limit.

With --ref only the older copies of that ref go: a pull request's run ends with it.
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
from operator import itemgetter

REF = 'refs/heads/dev'
NEXT = 'refs/heads/next-'
HEADS = 'refs/heads/'
PULL = 'refs/pull/'
MAIN = 'refs/heads/main'
KEPT = (REF, MAIN)
LIMIT = 9_000_000_000
# A run's id with its attempt, then a commit or content id.
RUN = re.compile(r'-\d{9,}(?:-\d+)?(?=-|$)')
IDENTITY = re.compile(r'-[0-9a-f]{12,64}(?=-|$)')


def kind(key: str) -> str:
    """What a cache holds and for which platform, whichever run saved it."""
    return IDENTITY.sub('', RUN.sub('', key))


def superseded(caches: list[dict]) -> list[dict]:
    """The caches that a newer one of the same kind and branch, or pull request, replaces.

    main keeps all: its environments differ only by the content id, so each looks like a copy.
    """
    newest: dict[tuple[str, str], dict] = {}
    older = []
    for cache in sorted(caches, key=itemgetter('created_at', 'id')):
        if cache['ref'] == MAIN:
            continue
        if before := newest.get((cache['ref'], kind(cache['key']))):
            older.append(before)
        newest[cache['ref'], kind(cache['key'])] = cache
    return older


def closed(caches: list[dict], branches: set[str], pulls: set[int]) -> list[dict]:
    """The caches of deleted branches and of pull requests that are no longer open."""
    gone = []
    for cache in caches:
        number = cache['ref'].removeprefix(PULL).partition('/')[0]
        if cache['ref'].startswith(PULL):
            unread = number.isdigit() and int(number) not in pulls
        else:
            unread = cache['ref'].startswith(HEADS) and cache['ref'] not in {*branches, *KEPT}
        if unread:
            gone.append(cache)
    return gone


def over_limit(caches: list[dict]) -> list[dict]:
    """The caches to drop until the rest fit: pull requests', other branches', then next-*'s."""

    def turn(cache: dict) -> int:
        ref = cache['ref']
        return 0 if ref.startswith(PULL) else 2 if ref.startswith(NEXT) else 1

    total = sum(cache['size_in_bytes'] for cache in caches)
    drop = []
    others = [cache for cache in caches if cache['ref'] not in KEPT]
    for cache in sorted(others, key=lambda c: (turn(c), c['last_accessed_at'], c['id'])):
        if total <= LIMIT:
            break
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
    parser.add_argument('--ref', help='remove only the older copies of this ref')
    parser.add_argument('--dry-run', action='store_true')
    args = parser.parse_args()
    home = f'repos/{args.repo}/actions/caches'
    listed = gh('--paginate', f'{home}?per_page=100', '--jq', '.actions_caches[] | @json')
    caches = [json.loads(line) for line in listed.splitlines()]
    left = {cache['id']: cache for cache in caches}
    said = 'would delete' if args.dry_run else 'deleted'
    if args.ref:
        drop = superseded([cache for cache in caches if cache['ref'] == args.ref])
    else:
        heads = gh('--paginate', f'repos/{args.repo}/git/matching-refs/heads/', '--jq', '.[].ref')
        opened = f'repos/{args.repo}/pulls?state=open&per_page=100'
        pulls = gh('--paginate', opened, '--jq', '.[].number')
        gone = closed(caches, set(heads.split()), {int(number) for number in pulls.split()})
        older = superseded([cache for cache in caches if cache not in gone])
        kept = [cache for cache in caches if cache not in gone and cache not in older]
        drop = [*gone, *older, *over_limit(kept)]
    for cache in drop:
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
