# SPDX-License-Identifier: BSD-3-Clause
"""Which test steps each CI shard of a platform runs (ADR-0121).

    ci_shard.py matrix PLATFORM             the shard names, ["1/4", ..., "4/4"]
    ci_shard.py static PLATFORM             its static part count, 0 without static checks
    ci_shard.py static-matrix PLATFORM      the static part names
    ci_shard.py crysta PLATFORM GROUP...    the full Crysta Python shard matrix
    ci_shard.py steps PLATFORM K/N CADENCE  key=true|false lines for $GITHUB_OUTPUT
    ci_shard.py plan PLATFORM CADENCE       every shard's steps and seconds
    ci_shard.py app-durations PLATFORM      pytest-split weights for the app Python group

tools/ci/ci-shards.json holds the shard count of each platform and the measured seconds of each
test unit (one or more workflow steps). Every shard runs its slice of the core tests (pytest-split
over the committed runtime bank), so each starts loaded with an equal share of their time. The
units then go longest first, each to the shard whose load after taking it is least, the lowest
shard on a tie. An app unit selects a shard that restores the producer's executable set.
On push and night, Linux and macOS also give each shard a slice of the app Python group.

CADENCE is pr, push or night: a unit declared for push runs on push and night, one declared for
night only at night, so the plan balances the units that actually run.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

TABLE = Path(__file__).resolve().parent / 'ci-shards.json'
APP_TIMINGS = TABLE.with_name('app-durations.json')
RUNTIME_SOURCE = TABLE.with_name('test-durations.json')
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


def static_count(data: dict, platform: str) -> int:
    """The static cohort can use a different number of runners from the tests."""
    if platform not in data['static']:
        return 0
    return data.get('static_shards', {}).get(platform, count(data, platform))


def app_weights(platform: str) -> dict[str, float]:
    """Use hosted phase totals where available and the runtime bank elsewhere."""
    # Matrix callers only need the shard table.
    sys.path.insert(0, str(TABLE.parent))
    from core_durations import weights  # noqa: PLC0415

    config = json.loads(RUNTIME_SOURCE.read_text(encoding='utf-8'))
    bank = TABLE.parents[2] / config['bank']
    observed = json.loads(APP_TIMINGS.read_text(encoding='utf-8'))['seconds'][platform]
    return weights(bank, ['tests/integration/app', 'tests/system/app']) | observed


def runs(unit: dict, cadence: str) -> bool:
    """Whether a unit declared for unit['when'] runs at this cadence."""
    when = unit.get('when', 'pr')
    return CADENCES.index(cadence) >= CADENCES.index(when)


def plan(data: dict, platform: str, cadence: str) -> list[dict]:
    """Each shard's units, whether it restores the app, and its expected seconds."""
    if cadence not in CADENCES:
        raise SystemExit(f'ci_shard: cadence {cadence!r} is not one of {", ".join(CADENCES)}')
    n = count(data, platform)
    core = float(data.get('core_tests', {}).get(platform, 0)) / n
    app_seconds = data.get('app_python', {}).get(platform, 0) if cadence != 'pr' else 0
    app_python = bool(app_seconds)
    shards = [
        {
            'units': [],
            'app': app_python,
            'app_python': app_python,
            'seconds': core + app_seconds / n,
        }
        for _ in range(n)
    ]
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
    if len(argv) == 2 and argv[0] in {'matrix', 'static-matrix'}:
        n = static_count(data, argv[1]) if argv[0] == 'static-matrix' else count(data, argv[1])
        print(json.dumps([f'{k}/{n}' for k in range(1, n + 1)]))
    elif len(argv) >= 3 and argv[0] == 'crysta':
        print(json.dumps(crysta_matrix(data, argv[1], argv[2:])))
    elif len(argv) == 2 and argv[0] == 'static':
        print(static_count(data, argv[1]))
    elif len(argv) == 2 and argv[0] == 'app-durations':
        print(json.dumps(app_weights(argv[1]), separators=(',', ':')))
    elif len(argv) == 4 and argv[0] == 'steps':
        platform, name, cadence = argv[1:]
        shards = plan(data, platform, cadence)
        mine = shards[shard_index(name, len(shards))]
        for unit in sorted(data['units']):
            print(f'{unit}={"true" if unit in mine["units"] else "false"}')
        print(f'app={"true" if mine["app"] else "false"}')
        print(f'app_python={"true" if mine["app_python"] else "false"}')
        units = mine['units'] + (['app Python'] if mine['app_python'] else [])
        print(
            f'ci-shard: {platform} {name} runs {", ".join(units) or "core tests only"}, '
            f'about {mine["seconds"] / 60:.0f} min',
            file=sys.stderr,
        )
    elif len(argv) == 3 and argv[0] == 'plan':
        shards = plan(data, argv[1], argv[2])
        for k, shard in enumerate(shards, 1):
            app = ' (restores the app)' if shard['app'] else ''
            units = shard['units'] + (['app Python'] if shard['app_python'] else [])
            minutes = shard['seconds'] / 60
            print(f'{k}/{len(shards)}\t{minutes:5.1f} min\t{", ".join(units) or "-"}{app}')
    else:
        print(__doc__, file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
