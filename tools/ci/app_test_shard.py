# SPDX-License-Identifier: BSD-3-Clause
"""Assign complete app test files to the CI shard, preserving pytest's order within each file."""

from __future__ import annotations

import json
import math
import os
from collections import defaultdict
from pathlib import Path
from statistics import mean

import pytest

from tools.ci import ci_shard, core_durations, qt_tier

APP_GROUP = ['tests/integration/app', 'tests/system/app']
CI = Path(__file__).resolve().parent


def app_weights(platform: str, cadence: str = 'push') -> dict[str, float]:
    """Use hosted phase totals where available and the runtime bank elsewhere."""
    config = json.loads((CI / 'test-durations.json').read_text(encoding='utf-8'))
    bank = CI.parents[1] / config['bank']
    observed = json.loads((CI / 'app-durations.json').read_text(encoding='utf-8'))
    weights = core_durations.weights(bank, APP_GROUP) | observed['seconds'][platform]
    if platform == 'Linux' and cadence == 'night':
        weights.update(observed['linux_balance']['seconds'])
    return weights


def chosen(node: str, group: set[str] | None) -> bool:
    """Whether the run's app group, if it has one, names this test's file."""
    return group is None or node.partition('::')[0] in group


def plan_files(
    nodes: list[str],
    weights: dict[str, float],
    count: int,
    start: list[float] | None = None,
    pinned: dict[str, int] | None = None,
) -> list[set[str]]:
    """Place the heaviest files first, estimating unmeasured nodes from the suite mean.

    `start` is what each shard already runs: its share of the Qt Quick files. A file longer than
    qt_tier.PIECE goes in pieces, balanced by case time when the plan has dedicated jobs.
    A group then names those tests instead of the file, with their original pytest execution
    order retained. A file of `pinned` runs whole in the shard it names, whose `start` already
    counts its time.
    """
    pinned = pinned or {}
    known = [weights[node] for node in nodes if node in weights]
    estimate = mean(known) if known else 1.0
    seconds: dict[str, float] = defaultdict(float)
    tests: dict[str, list[str]] = defaultdict(list)
    for node in nodes:
        path = node.partition('::')[0]
        if path in pinned:
            continue
        seconds[path] += weights.get(node, estimate)
        tests[path].append(node)
    units: list[tuple[float, str, frozenset[str]]] = []
    loads = start or [0.0] * count
    dedicated = any(not math.isfinite(load) for load in loads)
    for path, took in seconds.items():
        count_of = min(len(tests[path]), max(1, math.ceil(took / qt_tier.PIECE)))
        if count_of == 1:
            units.append((took, path, frozenset({path})))
            continue
        members = tests[path]
        if dedicated:
            members = sorted(members, key=lambda node: (-weights.get(node, estimate), node))
            placements = ci_shard.app_parts(
                [weights.get(node, estimate) for node in members],
                [0.0] * count_of,
                seed_parts=True,
            )
        else:
            placements = [index % count_of for index in range(len(members))]
        pieces: list[list[str]] = [[] for _ in range(count_of)]
        for piece, node in zip(placements, members, strict=True):
            pieces[piece].append(node)
        for piece, piece_members in enumerate(pieces):
            share = sum(weights.get(node, estimate) for node in piece_members)
            units.append((share, f'{path} {piece}', frozenset(piece_members)))
    groups: list[set[str]] = [set() for _ in range(count)]
    units.sort(key=lambda unit: (-unit[0], unit[1]))
    parts = ci_shard.app_parts([took for took, *_ in units], loads)
    for index, (_, _, members) in zip(parts, units, strict=True):
        groups[index] |= members
    for path, index in pinned.items():
        groups[index].add(path)
    return groups


def part_starts(table: dict, platform: str, cadence: str) -> tuple[list[float], dict[str, int]]:
    """What each part runs besides its share of the files, and the part of each file kept whole."""
    shards = ci_shard.plan(table, platform, cadence)
    pinned = {path: k for k, shard in enumerate(shards) for path in shard.get('app_files', ())}
    # The plan counts an average share of these files in a part's seconds; here they are placed.
    placed = [shard.get('app_share', 0) for shard in shards]
    loads = ci_shard.app_tier_loads(shards)
    return [load - share for load, share in zip(loads, placed, strict=True)], pinned


def keep(items: list[pytest.Item], selected: set[str], long_nodes: set[str]) -> list[pytest.Item]:
    """Leave this part's tests in `items`, and return the others."""
    kept, deselected = [], []
    for item in items:
        mine = item.nodeid not in long_nodes and (
            item.nodeid in selected or item.nodeid.partition('::')[0] in selected
        )
        target = kept if mine else deselected
        target.append(item)
    items[:] = kept
    return deselected


@pytest.hookimpl(trylast=True)
def pytest_collection_modifyitems(config: pytest.Config, items: list[pytest.Item]) -> None:
    """Apply the workflow's shard selection after pytest and its plugins finish collecting."""
    platform = os.environ.get('EDI_APP_TEST_PLATFORM', '')
    name = os.environ.get('EDI_APP_TEST_SHARD', '')
    table = ci_shard.table()
    if platform not in table['app_python']:
        raise pytest.UsageError(f'app test shard: no app timings for platform {platform!r}')
    cadence = os.environ.get('CI_CADENCE') or 'night'
    count = ci_shard.count(table, platform, cadence)
    try:
        index = ci_shard.shard_index(name, count)
    except SystemExit as error:
        raise pytest.UsageError(str(error)) from error
    group = qt_tier.group_paths()
    long_nodes = set(ci_shard.long_app_group()['nodes'])
    nodes = [i.nodeid for i in items if i.nodeid not in long_nodes and chosen(i.nodeid, group)]
    # Each part already runs its Qt Quick files and its units (tools/ci/ci_shard.py).
    start, pinned = part_starts(table, platform, cadence)
    if not math.isfinite(start[index]):
        raise pytest.UsageError(f'app test shard: {name} has a dedicated unit')
    selected = plan_files(nodes, app_weights(platform, cadence), count, start, pinned)[index]
    config.hook.pytest_deselected(items=keep(items, selected, long_nodes))
