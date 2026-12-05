# SPDX-License-Identifier: BSD-3-Clause
"""Which test steps each CI shard of a platform runs (ADR-0121).

    ci_shard.py matrix PLATFORM             the shard names, ["1/4", ..., "4/4"]
    ci_shard.py static PLATFORM             its static part count, 0 without static checks
    ci_shard.py crysta PLATFORM GROUP...    the full Crysta Python shard matrix
    ci_shard.py steps PLATFORM K/N CADENCE  key=true|false lines for $GITHUB_OUTPUT
    ci_shard.py plan PLATFORM CADENCE       every shard's steps and seconds

tools/ci/ci-shards.json holds the shard count of each platform and the measured seconds of each
test unit (one or more workflow steps). Every shard runs its slice of the core tests (pytest-split
over the committed runtime bank), so each starts loaded with an equal share of their time. The
units then go longest first, each to the shard whose load after taking it is least, the lowest
shard on a tie. An app unit selects a shard that restores the producer's executable set.

CADENCE is pr, push or night: a unit declared for push runs on push and night, one declared for
night only at night, so the plan balances the units that actually run.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

TABLE = Path(__file__).resolve().parent / 'ci-shards.json'
CADENCES = ('pr', 'push', 'night')


def table() -> dict:
    """The committed shard table."""
    return json.loads(TABLE.read_text(encoding='utf-8'))


def count(data: dict, platform: str) -> int:
    """The platform's shard count, refusing a platform the table does not name."""
    shards = data['shards']
    if platform not in shards:
        raise SystemExit(f'ci_shard: no shard count for {platform} in {TABLE.name}')
    return int(shards[platform])


def runs(unit: dict, cadence: str) -> bool:
    """Whether a unit declared for unit['when'] runs at this cadence."""
    when = unit.get('when', 'pr')
    return CADENCES.index(cadence) >= CADENCES.index(when)


def plan(data: dict, platform: str, cadence: str) -> list[dict]:
    """Each shard's units, whether it builds the app, and its expected seconds."""
    if cadence not in CADENCES:
        raise SystemExit(f'ci_shard: cadence {cadence!r} is not one of {", ".join(CADENCES)}')
    n = count(data, platform)
    core = float(data.get('core_tests', {}).get(platform, 0)) / n
    shards = [{'units': [], 'app': False, 'seconds': core} for _ in range(n)]
    units = [
        (float(unit['seconds'][platform]), name, unit)
        for name, unit in data['units'].items()
        if platform in unit['seconds'] and runs(unit, cadence)
    ]
    for seconds, name, unit in sorted(units, key=lambda item: (-item[0], item[1])):
        best = min(range(n), key=lambda i: (shards[i]['seconds'], i))
        shards[best]['seconds'] += seconds
        shards[best]['app'] = shards[best]['app'] or bool(unit.get('app'))
        shards[best]['units'].append(name)
    return shards


def crysta_matrix(data: dict, platform: str, groups: list[str]) -> list[dict[str, str]]:
    """One runtime-balanced Crysta shard per group and slot."""
    counts = data['crysta_python_full'][platform]
    return [
        {'group': group, 'select': '!nightly' if group == 'others' else group, 'shard': f'{k}/{n}'}
        for group in groups
        for n in (counts[group],)
        for k in range(1, n + 1)
    ]


def shard_index(name: str, n: int) -> int:
    """The 0-based index of shard 'k/n', refusing another count."""
    k, _, of = name.partition('/')
    if not (k.isdigit() and of.isdigit() and int(of) == n and 1 <= int(k) <= n):
        raise SystemExit(f'ci_shard: shard {name!r} is not k/{n}')
    return int(k) - 1


def main(argv: list[str]) -> int:
    """Print the matrix, one shard's step switches, or the whole plan."""
    data = table()
    if len(argv) == 2 and argv[0] == 'matrix':
        n = count(data, argv[1])
        print(json.dumps([f'{k}/{n}' for k in range(1, n + 1)]))
        return 0
    if len(argv) >= 3 and argv[0] == 'crysta':
        print(json.dumps(crysta_matrix(data, argv[1], argv[2:])))
        return 0
    if len(argv) == 2 and argv[0] == 'static':
        print(count(data, argv[1]) if argv[1] in data.get('static', []) else 0)
        return 0
    if len(argv) == 4 and argv[0] == 'steps':
        platform, name, cadence = argv[1:]
        shards = plan(data, platform, cadence)
        mine = shards[shard_index(name, len(shards))]
        for unit in sorted(data['units']):
            print(f'{unit}={"true" if unit in mine["units"] else "false"}')
        print(f'app={"true" if mine["app"] else "false"}')
        print(
            f'ci-shard: {platform} {name} runs {", ".join(mine["units"]) or "core tests only"}, '
            f'about {mine["seconds"] / 60:.0f} min',
            file=sys.stderr,
        )
        return 0
    if len(argv) == 3 and argv[0] == 'plan':
        for k, shard in enumerate(plan(data, argv[1], argv[2]), 1):
            app = ' (builds the app)' if shard['app'] else ''
            units = ', '.join(shard['units']) or '-'
            print(f'{k}/{count(data, argv[1])}\t{shard["seconds"] / 60:5.1f} min\t{units}{app}')
        return 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
