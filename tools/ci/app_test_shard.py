# SPDX-License-Identifier: BSD-3-Clause
"""Assign complete app test files to the CI shard, preserving pytest's order within each file."""

from __future__ import annotations

import json
import os
from collections import defaultdict
from pathlib import Path
from statistics import mean

import pytest

from tools.ci import ci_shard, core_durations

APP_GROUP = ['tests/integration/app', 'tests/system/app']
CI = Path(__file__).resolve().parent


def app_weights(platform: str) -> dict[str, float]:
    """Use hosted phase totals where available and the runtime bank elsewhere."""
    config = json.loads((CI / 'test-durations.json').read_text(encoding='utf-8'))
    bank = CI.parents[1] / config['bank']
    observed = json.loads((CI / 'app-durations.json').read_text(encoding='utf-8'))
    return core_durations.weights(bank, APP_GROUP) | observed['seconds'][platform]


def plan_files(nodes: list[str], weights: dict[str, float], count: int) -> list[set[str]]:
    """Place the heaviest files first, estimating unmeasured nodes from the suite mean."""
    known = [weights[node] for node in nodes if node in weights]
    estimate = mean(known) if known else 1.0
    seconds: dict[str, float] = defaultdict(float)
    for node in nodes:
        seconds[node.partition('::')[0]] += weights.get(node, estimate)
    groups: list[set[str]] = [set() for _ in range(count)]
    loads = [0.0] * count
    for path in sorted(seconds, key=lambda path: (-seconds[path], path)):
        index = loads.index(min(loads))
        loads[index] += seconds[path]
        groups[index].add(path)
    return groups


@pytest.hookimpl(trylast=True)
def pytest_collection_modifyitems(config: pytest.Config, items: list[pytest.Item]) -> None:
    """Apply the workflow's shard selection after pytest and its plugins finish collecting."""
    platform = os.environ.get('EDI_APP_TEST_PLATFORM', '')
    name = os.environ.get('EDI_APP_TEST_SHARD', '')
    table = ci_shard.table()
    if platform not in table['app_python']:
        raise pytest.UsageError(f'app test shard: no app timings for platform {platform!r}')
    count = ci_shard.count(table, platform)
    try:
        index = ci_shard.shard_index(name, count)
    except SystemExit as error:
        raise pytest.UsageError(str(error)) from error
    weights = app_weights(platform)
    selected = plan_files([item.nodeid for item in items], weights, count)[index]
    kept, deselected = [], []
    for item in items:
        target = kept if item.nodeid.partition('::')[0] in selected else deselected
        target.append(item)
    items[:] = kept
    config.hook.pytest_deselected(items=deselected)
