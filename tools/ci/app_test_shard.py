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


def app_weights(platform: str) -> dict[str, float]:
    """Use hosted phase totals where available and the runtime bank elsewhere."""
    config = json.loads((CI / 'test-durations.json').read_text(encoding='utf-8'))
    bank = CI.parents[1] / config['bank']
    observed = json.loads((CI / 'app-durations.json').read_text(encoding='utf-8'))
    return core_durations.weights(bank, APP_GROUP) | observed['seconds'][platform]


def chosen(node: str, group: set[str] | None) -> bool:
    """Whether the run's app group, if it has one, names this test's file."""
    return group is None or node.partition('::')[0] in group


def plan_files(
    nodes: list[str], weights: dict[str, float], count: int, start: list[float] | None = None
) -> list[set[str]]:
    """Place the heaviest files first, estimating unmeasured nodes from the suite mean.

    `start` is what each shard already runs: its share of the Qt Quick files. A file longer than
    qt_tier.PIECE goes in pieces, each every m-th of its tests, to different shards; a group then
    names those tests instead of the file.
    """
    known = [weights[node] for node in nodes if node in weights]
    estimate = mean(known) if known else 1.0
    seconds: dict[str, float] = defaultdict(float)
    tests: dict[str, list[str]] = defaultdict(list)
    for node in nodes:
        path = node.partition('::')[0]
        seconds[path] += weights.get(node, estimate)
        tests[path].append(node)
    units: list[tuple[float, str, frozenset[str]]] = []
    for path, took in seconds.items():
        count_of = min(len(tests[path]), max(1, math.ceil(took / qt_tier.PIECE)))
        if count_of == 1:
            units.append((took, path, frozenset({path})))
            continue
        for piece in range(count_of):
            chosen = tests[path][piece::count_of]
            share = sum(weights.get(node, estimate) for node in chosen)
            units.append((share, f'{path} {piece}', frozenset(chosen)))
    groups: list[set[str]] = [set() for _ in range(count)]
    loads = list(start or [0.0] * count)
    for took, _, members in sorted(units, key=lambda unit: (-unit[0], unit[1])):
        index = loads.index(min(loads))
        loads[index] += took
        groups[index] |= members
    return groups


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
    nodes = [node for item in items if chosen(node := item.nodeid, group)]
    # Each part already runs its Qt Quick files and its units (tools/ci/ci_shard.py).
    start = [shard['seconds'] for shard in ci_shard.plan(table, platform, cadence)]
    selected = plan_files(nodes, app_weights(platform), count, start)[index]
    kept, deselected = [], []
    for item in items:
        mine = item.nodeid in selected or item.nodeid.partition('::')[0] in selected
        target = kept if mine else deselected
        target.append(item)
    items[:] = kept
    config.hook.pytest_deselected(items=deselected)
