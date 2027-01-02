# SPDX-License-Identifier: BSD-3-Clause
"""Which test steps each CI shard of a platform runs (ADR-0121).

    ci_shard.py matrix PLATFORM [CADENCE]   the shard names, ["1/4", ..., "4/4"]
    ci_shard.py app-matrix PLATFORM CADENCE  part names that run the app test tiers
    ci_shard.py unit-matrix PLATFORM CADENCE UNIT  part names that run the named unit
    ci_shard.py static PLATFORM             its static part count, 0 without static checks
    ci_shard.py static-matrix PLATFORM [apart]  the static part names, and `apart` if asked
    ci_shard.py crysta PLATFORM GROUP...    the full Crysta Python shard matrix
    ci_shard.py steps PLATFORM K/N CADENCE [CORE]  key=true|false lines for $GITHUB_OUTPUT;
                                        CORE is false on a route without core tests
    ci_shard.py plan PLATFORM CADENCE       every shard's steps and seconds

tools/ci/ci-shards.json holds the shard count of each platform, a larger one where the full runs
need it (`full_shards` or `night_shards`), and the measured seconds of each test unit.
Every shard runs its slice of the core tests (pytest-split over the committed runtime bank), so
each starts loaded with an equal share of their time. The units then go longest first, each to the
shard whose load after taking it is least, the lowest shard on a tie. An app unit selects a shard
that restores the producer's executable set. On a pull request a platform may run one unit in the
last part alone (`pr_apart`): that part runs no core tests, which split over the other parts.
On push and night the remaining Linux and macOS parts also share the app Python group.
The units of `full_apart` (push) and `night_apart` (night) have their own parts with no core,
Python app or Qt Quick slice. `night_more` adds general parts at night.
A file of `night_together` builds one shared set-up, so all its tests run in one part, which
takes no core tests and fewer others for it. `night_start` is what a part needs before its first
test.

CADENCE is pr, push or night: a unit declared for push runs on push and night, one declared for
night only at night, so the plan balances the units that actually run. The release candidate gives
macOS the push cadence, every other full run gives night (ADR-0147).
"""

from __future__ import annotations

import json
import math
import sys
from collections import Counter, defaultdict
from pathlib import Path

TABLE = Path(__file__).resolve().parent / 'ci-shards.json'
GROUPS = TABLE.parents[2] / 'tests/test-groups.json'
sys.path.insert(0, str(TABLE.parent))

import qt_tier  # noqa: E402 - beside this script

CADENCES = ('pr', 'push', 'night')
# A platform's nightly and candidate parts: only what tests that platform's behaviour (ADR-0147).
PLATFORM = 'platform'
# The units that check whole projects and documents and record no test of their own. A part with
# nothing else says so in its record, since Report refuses a test part without one.
UNCOUNTED = {'cli_projects', 'replay', 'replay_lessons'}


def table() -> dict:
    """The committed shard table."""
    return json.loads(TABLE.read_text(encoding='utf-8'))


def long_app_group() -> dict:
    """The app cases that need one part each in a full run."""
    return json.loads(GROUPS.read_text(encoding='utf-8'))['groups']['app-long']


def long_app_nodes(platform: str, cadence: str) -> tuple[str, ...]:
    """None on a pull request, whose counts a job with tools/ci alone checked out also reads."""
    if cadence not in {'night', 'push'}:
        return ()
    group = long_app_group()
    return tuple(group['nodes']) if platform == group['platform'] else ()


def count(data: dict, platform: str, cadence: str = 'pr') -> int:
    """The platform's shard count, refusing a platform the table does not name."""
    shards = data['shards']
    if platform not in shards:
        raise SystemExit(f'ci_shard: no shard count for {platform} in {TABLE.name}')
    if cadence == PLATFORM:
        return int(data['platform_shards'][platform])
    long_parts = len(long_app_nodes(platform, cadence))
    if cadence == 'night' and platform in data.get('night_shards', {}):
        more = data.get('night_more', {}).get(platform, 0)
        return int(data['night_shards'][platform]) + int(more) + long_parts
    if cadence != 'pr':
        return int(data.get('full_shards', {}).get(platform, shards[platform])) + long_parts
    return int(shards[platform])


def static_count(data: dict, platform: str) -> int:
    """The static cohort can use a different number of runners from the tests."""
    if platform not in data.get('static', []):
        return 0
    return data.get('static_shards', {}).get(platform, count(data, platform))


def static_apart() -> list[str]:
    """The files tools/ci/static-checks-apart.txt lists."""
    lines = (TABLE.parent / 'static-checks-apart.txt').read_text(encoding='utf-8').splitlines()
    return [line for line in lines if line.strip() and not line.startswith('#')]


def qt_loads(platform: str, n: int, start: list[float]) -> list[float]:
    """Each part's Qt Quick seconds, or none where no Qt Quick file was timed."""
    return qt_tier.loads(platform, n, start) if qt_tier.measured(platform) else [0.0] * n


def unit_seconds(unit: dict, cadence: str) -> dict:
    """A unit's seconds per platform; a unit that runs longer at night says so in night_seconds."""
    if cadence == 'night':
        return unit['seconds'] | unit.get('night_seconds', {})
    return unit['seconds']


def night_table(data: dict, key: str, platform: str, cadence: str) -> dict:
    """The platform's entry of a table that only the night uses."""
    return data.get(key, {}).get(platform, {}) if cadence == 'night' else {}


def runs(unit: dict, cadence: str) -> bool:
    """Whether a unit declared for unit['when'] runs at this cadence."""
    when = unit.get('when', 'pr')
    return CADENCES.index(cadence) >= CADENCES.index(when)


def plan(data: dict, platform: str, cadence: str, *, qt: bool = True) -> list[dict]:
    """Each shard's units, whether it restores the app, and its expected seconds."""
    if cadence == PLATFORM:
        return platform_plan(data, platform)
    if cadence not in CADENCES:
        raise SystemExit(f'ci_shard: cadence {cadence!r} is not one of {", ".join(CADENCES)}')
    n = count(data, platform, cadence)
    apart = dedicated_units(data, platform, cadence)
    long_nodes = long_app_nodes(platform, cadence)
    cores = n - len(apart) - len(long_nodes)
    if cores < 1 or any(
        platform not in data['units'].get(unit, {}).get('seconds', {}) for unit in apart
    ):
        raise SystemExit(f'ci_shard: {platform} cannot run {apart!r} in dedicated parts')
    start = night_table(data, 'night_start', platform, cadence)
    ready = float(start.get('part', 0))
    together = night_table(data, 'night_together', platform, cadence)
    # The first parts take a file with a long set-up each, and no core tests beside it.
    sharing = cores - len(together)
    core = float(data.get('core_tests', {}).get(platform, 0)) / sharing + start.get('core', 0)
    app_seconds = app_total(data, platform, cadence)
    app_python = bool(app_seconds)
    app_seconds = max(app_seconds - sum(together.values()), 0)
    shards = [
        {
            'units': [],
            'app': app_python,
            'app_python': app_python,
            'seconds': ready + core + app_seconds / sharing,
            'app_share': app_seconds / sharing,
            'app_files': [],
            'core_shard': f'{k}/{sharing}',
        }
        for k in range(1, sharing + 1)
    ]
    shards[:0] = [
        {
            'units': [],
            'app': app_python,
            'app_python': app_python,
            'seconds': ready + seconds,
            'app_files': [path],
            'core_shard': 'none',
        }
        for path, seconds in sorted(together.items(), key=lambda item: (-item[1], item[0]))
    ]
    for name in apart:
        unit = data['units'][name]
        seconds = ready + float(unit_seconds(unit, cadence)[platform])
        shards.append({
            'units': [name],
            'app': bool(unit.get('app')),
            'app_python': False,
            'seconds': seconds,
            'core_shard': 'none',
        })
    if long_nodes:
        group = long_app_group()
        shards.extend(
            {
                'units': [],
                'app': True,
                'app_python': False,
                'seconds': ready + group['seconds_per_node'],
                'core_shard': 'none',
                'long_app_node': node,
                'long_app_minutes': group['timeout_minutes'],
            }
            for node in long_nodes
        )
    units = [
        (float(unit_seconds(unit, cadence)[platform]), name, unit)
        for name, unit in data['units'].items()
        if platform in unit['seconds'] and runs(unit, cadence) and name not in apart
    ]
    for seconds, name, unit in sorted(units, key=lambda item: (-item[0], item[1])):
        best = min(range(cores), key=lambda i: (shards[i]['seconds'], i))
        shards[best]['seconds'] += seconds
        shards[best]['app'] = shards[best]['app'] or bool(unit.get('app'))
        shards[best]['units'].append(name)
    # The units go first: the Qt Quick pieces then fill the parts with the least, so a part
    # with a long unit takes fewer of them.
    if qt and cadence != 'pr' and app_python:
        start = app_tier_loads(shards)
        for shard, seconds in zip(shards, qt_loads(platform, n, start), strict=True):
            shard['seconds'] += seconds
    return shards


def dedicated_units(data: dict, platform: str, cadence: str) -> tuple[str, ...]:
    if cadence == 'night':
        return tuple(data.get('night_apart', {}).get(platform, ()))
    if cadence == 'push':
        return tuple(data.get('full_apart', {}).get(platform, ()))
    if cadence == 'pr' and (unit := data.get('pr_apart', {}).get(platform)):
        return (unit,)
    return ()


def app_total(data: dict, platform: str, cadence: str) -> float:
    if cadence == 'pr':
        return 0
    normal = data.get('app_python', {}).get(platform, 0)
    return data.get('night_app_python', {}).get(platform, normal) if cadence == 'night' else normal


def app_tier_loads(shards: list[dict]) -> list[float]:
    """A dedicated unit cannot receive an app-tier test."""
    return [shard['seconds'] if shard['app_python'] else math.inf for shard in shards]


def app_parts(
    seconds: list[float],
    start: list[float],
    *,
    seed_parts: bool = False,
    spread: list[str | None] | None = None,
) -> list[int]:
    """Balance the parts' load, spreading pieces of each named file.

    With `seed_parts` no part stays empty: the last units go to the parts that have none yet.
    """
    loads = list(start)
    eligible = [index for index in range(len(loads)) if math.isfinite(loads[index])]
    seed_parts = seed_parts or len(eligible) != len(loads)
    empty = set(eligible) if seed_parts else set()
    groups = spread if spread is not None else [None] * len(seconds)
    assignments: dict[str, Counter[int]] = defaultdict(Counter)
    parts = []
    for left, took, group in zip(range(len(seconds), 0, -1), seconds, groups, strict=True):
        placed = assignments[group] if group is not None else None
        if empty and left <= len(empty):
            index = min(empty, key=lambda part: (loads[part], part))
        elif placed is None:
            index = min(eligible, key=loads.__getitem__)
        else:
            _, _, index = min((placed[part], loads[part], part) for part in eligible)
        empty.discard(index)
        if placed is not None:
            placed[index] += 1
        loads[index] += took
        parts.append(index)
    return parts


def ends(data: dict, platform: str, cadence: str) -> list[float]:
    """The second each part's tests are planned to end, its set-up included.

    The app's Python files go to the parts with the least, so their time fills those first.
    """
    shards = plan(data, platform, cadence)
    counted = bool(night_table(data, 'night_start', platform, cadence))
    set_up = data.get('platform_set_up' if cadence == PLATFORM else 'set_up', {})
    before = 0 if counted else set_up.get(platform, 0)
    loads = [before + shard['seconds'] - shard.get('app_share', 0) for shard in shards]
    left = sum(shard.get('app_share', 0) for shard in shards)
    filled: list[int] = []
    order = sorted((load, k) for k, load in enumerate(loads) if shards[k]['app_python'])
    for at, (load, k) in enumerate(order):
        filled.append(k)
        following = order[at + 1][0] if at + 1 < len(order) else math.inf
        level = min(following, load + left / len(filled))
        left -= (level - load) * len(filled)
        for part in filled:
            loads[part] = level
        if left <= 0:
            break
    return loads


def unit_loads(platform: str, cadence: str, n: int) -> list[float] | None:
    """Each part's seconds before its Qt Quick files, None where the plan has no n parts."""
    data = table()
    if cadence not in CADENCES or platform not in data['shards']:
        return None
    if count(data, platform, cadence) != n:
        return None
    if not data.get('app_python', {}).get(platform) or cadence == 'pr':
        return None
    return app_tier_loads(plan(data, platform, cadence, qt=False))


def platform_plan(data: dict, platform: str) -> list[dict]:
    """The platform's own units and its app group, the units balanced by their seconds."""
    names = data['platform_units'][platform]
    if unknown := set(names) - set(data['units']):
        raise SystemExit(f'ci_shard: {platform} platform units {sorted(unknown)} are not units')
    n = count(data, platform, PLATFORM)
    shared = data['platform_seconds'][platform]
    app = shared['app_python'] / n
    each = app + (shared['qt'] + shared['core']) / n
    shards = [
        {'units': [], 'app': True, 'app_python': True, 'seconds': each, 'app_share': app}
        for _ in range(n)
    ]
    units = sorted((-float(data['units'][name]['seconds'][platform]), name) for name in names)
    for seconds, name in units:
        best = min(range(len(shards)), key=lambda i: (shards[i]['seconds'], i))
        shards[best]['seconds'] -= seconds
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


def test_units(shard: dict) -> list[str]:
    if node := shard.get('long_app_node'):
        return [node]
    return shard['units'] + (['app Python'] if shard['app_python'] else [])


def counts_nothing(shard: dict) -> bool:
    """Whether no step of this part records a test."""
    return shard.get('core_shard') == 'none' and set(test_units(shard)) <= UNCOUNTED


def show_steps(data: dict, platform: str, name: str, cadence: str, core: str = 'true') -> None:
    shards = plan(data, platform, cadence)
    mine = shards[shard_index(name, len(shards))]
    for unit in sorted(data['units']):
        print(f'{unit}={"true" if unit in mine["units"] else "false"}')
    # The demo's parts are units of their own. One step plays those of this part (app-ui-test).
    demo = [
        unit.removeprefix('app_demo_')
        for unit in sorted(mine['units'])
        if unit.startswith('app_demo_')
    ]
    print(f'app_nightly={"true" if demo else "false"}')
    print(f'demo_parts={" ".join(demo)}')
    print(f'app={"true" if mine["app"] else "false"}')
    print(f'app_tiers={"true" if mine["app_python"] else "false"}')
    # A unit named more than once among the dedicated units has that many parts.
    alike = [index for index, shard in enumerate(shards) if shard['units'] == mine['units']]
    print(f'unit_part={alike.index(shard_index(name, len(shards))) + 1}/{len(alike)}')
    print(f'long_app_node={mine.get("long_app_node", "")}')
    print(f'long_app_minutes={mine.get("long_app_minutes", 24)}')
    # A route without core tests restores no app either, so none of its parts records a test.
    if core == 'false' or counts_nothing(mine):
        import outcomes  # noqa: PLC0415 - crysta's plan reads this file and keeps no outcomes

        if record := outcomes.writer(f'plan {name}'):
            record.plan([])
    share = mine.get('core_shard', name)
    print(f'core_shard={share}')
    units = test_units(mine)
    if share != 'none':
        units = [f'core {share}', *units]
    print(
        f'ci-shard: {platform} {name} runs {", ".join(units)}, '
        f'about {mine["seconds"] / 60:.0f} min',
        file=sys.stderr,
    )


def main(argv: list[str]) -> int:
    """Print the matrix, one shard's step switches, or the whole plan."""
    data = table()
    if argv[:1] == ['static-matrix'] and len(argv) in {2, 3} and argv[2:] in ([], ['apart']):
        n = static_count(data, argv[1])
        parts = [f'{k}/{n}' for k in range(1, n + 1)]
        # The analyzer on the files listed apart: a part of its own, nightly and release only.
        if argv[2:] and n and static_apart():
            parts.append('apart')
        print(json.dumps(parts))
    elif (len(argv) == 2 and argv[0] == 'matrix') or (
        len(argv) == 3 and argv[0] == 'matrix' and argv[2] in {*CADENCES, PLATFORM}
    ):
        n = count(data, *argv[1:])
        print(json.dumps([f'{k}/{n}' for k in range(1, n + 1)]))
    elif (len(argv) == 3 and argv[0] == 'app-matrix') or (
        len(argv) == 4 and argv[0] == 'unit-matrix'
    ):
        shards = plan(data, *argv[1:3], qt=False)
        parts = [
            f'{i}/{len(shards)}'
            for i, shard in enumerate(shards, 1)
            if (argv[3] in shard['units'] if argv[0] == 'unit-matrix' else shard['app_python'])
        ]
        print(json.dumps(parts))
    elif len(argv) >= 3 and argv[0] == 'crysta':
        print(json.dumps(crysta_matrix(data, argv[1], argv[2:])))
    elif len(argv) == 2 and argv[0] == 'static':
        print(static_count(data, argv[1]))
    elif argv == ['long-app-nodes'] or (len(argv) == 3 and argv[0] == 'long-app-nodes'):
        nodes = long_app_nodes(*argv[1:]) if argv[1:] else long_app_group()['nodes']
        if nodes:
            print('\n'.join(nodes))
    elif len(argv) in {4, 5} and argv[0] == 'steps' and argv[4:] in ([], ['true'], ['false']):
        show_steps(data, *argv[1:])
    elif len(argv) == 3 and argv[0] == 'plan':
        shards = plan(data, argv[1], argv[2])
        for k, shard in enumerate(shards, 1):
            app = ' (restores the app)' if shard['app'] else ''
            units = test_units(shard)
            minutes = shard['seconds'] / 60
            print(f'{k}/{len(shards)}\t{minutes:5.1f} min\t{", ".join(units) or "-"}{app}')
    else:
        print(__doc__, file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
