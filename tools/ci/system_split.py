# SPDX-License-Identifier: BSD-3-Clause
"""Give each system part whole test files, so a costly fixture is built once per run (ADR-0147).

    EDI_SYSTEM_PART=3/16 EDI_SYSTEM_SECONDS=FILE python -m pytest -p tools.ci.system_split ...

With no EDI_SYSTEM_SECONDS file, only the committed timing estimates are used.

Split test by test, every part built the same observers of the app again. Here a file stays in one
part. The files of a list in ci-shards.json `system_together` share an observer, so they run in one
part, in the list's order. Another file that takes longer than an average part is cut into runs of
neighbouring tests, never inside the walk of one tutorial lesson; one that builds an app of its own
(the `nightly-only` group) is not cut.

Both variables are read once and removed, so a pytest that a test starts runs all it collects.
"""

from __future__ import annotations

import json
import math
import os
import re
from pathlib import Path
from statistics import mean

ROOT = Path(__file__).resolve().parents[2]
# Seconds of the Linux parts of run 52799493175, and of earlier nights for tests it did not reach:
# slow tests by name, and for the others of a file one typical time under the file's name. A
# recorded time replaces them. Tutorial walks that no run has timed have a time calculated from
# single walks.
FIRST = ROOT / 'tools/ci/system-seconds.json'
# A test's name up to the lesson it walks: the steps of that walk follow the lesson's number.
WALK = re.compile(r'.*\[(?:\w+:)?lesson-\d+\.\d+(?=[-\]])')


def walk(test: str) -> str:
    """The lesson walk a test belongs to, or the test itself."""
    found = WALK.match(test)
    return found[0] if found else test


def whole_files() -> tuple[list[list[str]], set[str]]:
    """The files that share an observer, list by list, and every file that is never cut."""
    shards = json.loads((ROOT / 'tools/ci/ci-shards.json').read_text(encoding='utf-8'))
    groups = json.loads((ROOT / 'tests/test-groups.json').read_text(encoding='utf-8'))['groups']
    together = shards['system_together']
    named = [path for files in together for path in files]
    missing = [path for path in named if not (ROOT / path).is_file()]
    if missing or len(set(named)) != len(named):
        raise SystemExit(f'system-split: system_together has missing or repeated files: {missing}')
    return together, {*named, *groups['nightly-only']['paths']}


def split(
    tests: list[str],
    seconds: dict[str, float],
    parts: int,
    together: list[list[str]],
    whole: set[str],
) -> list[list[str]]:
    """Each part's tests, longest unit first to the part with the least so far."""
    recorded = {test: seconds.get(test, seconds.get(test.split('::')[0])) for test in tests}
    known = [time for time in recorded.values() if time is not None]
    average = mean(known) if known else 1.0
    cost = {test: average if time is None else time for test, time in recorded.items()}
    files: dict[str, list[str]] = {}
    for test in tests:
        files.setdefault(test.split('::')[0], []).append(test)
    limit = sum(cost.values()) / parts
    units = [[test for path in paths for test in files.pop(path, [])] for paths in together]
    for path, own in files.items():
        total = sum(cost[test] for test in own)
        pieces = 1 if path in whole else max(1, math.ceil(total / limit)) if limit else 1
        unit, filled = [], 0.0
        for test, after in zip(own, [*own[1:], ''], strict=True):
            unit.append(test)
            filled += cost[test]
            if pieces > 1 and filled >= total / pieces and walk(test) != walk(after):
                units.append(unit)
                unit, filled = [], 0.0
        units.append(unit)
    sized = sorted(
        ((sum(cost[test] for test in unit), unit) for unit in units if unit),
        key=lambda row: (-row[0], row[1][0]),
    )
    chosen: list[list[str]] = [[] for _ in range(parts)]
    sums = [0.0] * parts
    for total, unit in sized:
        least = sums.index(min(sums))
        sums[least] += total
        chosen[least] += unit
    return chosen


class Splitter:
    """Keep this part's tests of everything pytest collected."""

    def __init__(self, part: str, recorded: str) -> None:
        self.part, self.parts = (int(number) for number in part.split('/'))
        if not 1 <= self.part <= self.parts:
            raise SystemExit(f'system-split: no part {part}')
        path = Path(recorded)
        self.seconds = json.loads(FIRST.read_text(encoding='utf-8'))
        if recorded and path.is_file():
            self.seconds.update(json.loads(path.read_text(encoding='utf-8')))

    def pytest_collection_modifyitems(self, config, items: list) -> None:
        """Select the part's tests and run a shared observer's files in their order."""
        together, whole = whole_files()
        tests = [item.nodeid for item in items]
        mine = split(tests, self.seconds, self.parts, together, whole)[self.part - 1]
        order = {test: number for number, test in enumerate(mine)}
        config.hook.pytest_deselected(items=[item for item in items if item.nodeid not in order])
        items[:] = sorted(
            (item for item in items if item.nodeid in order), key=lambda item: order[item.nodeid]
        )
        files = len({test.split('::')[0] for test in mine})
        print(f'system-split: part {self.part}/{self.parts}, {len(items)} tests of {files} files')


def pytest_configure(config) -> None:
    """Split only when the part is named, in this process alone."""
    part, recorded = (
        os.environ.pop('EDI_SYSTEM_PART', ''),
        os.environ.pop('EDI_SYSTEM_SECONDS', ''),
    )
    if part:
        config.pluginmanager.register(Splitter(part, recorded))
