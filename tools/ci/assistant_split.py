# SPDX-License-Identifier: BSD-3-Clause
"""Choose one part's cases of the assistant's interface or project-load tests by measured seconds.

    python3 tools/ci/assistant_split.py PROGRAM K/N < CASES

Each line of CASES is a function, or `function:data row`. PROGRAM lists its data rows. A function
that takes longer than half a part is cut into its rows. The longest unit goes first, each to the
part with the least so far, and a part runs its cases in the order given. The seconds are in
assistant-seconds.json; a case that has none counts as the average.
"""

from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path
from statistics import mean

import ci_shard
import outcomes

SECONDS = Path(__file__).resolve().parent / 'assistant-seconds.json'
Known = dict[str, float | dict[str, float]]


def cost(case: str, known: Known, average: float) -> float:
    """The seconds of a function or of one data row."""
    function, _, tag = case.partition(':')
    took = known.get(function, average)
    if isinstance(took, dict):
        return took.get(tag, mean(took.values())) if tag else sum(took.values())
    return took


def split(
    cases: list[str], rows: dict[str, list[str]], known: Known, parts: int
) -> list[list[str]]:
    """Each part's cases; every case, or every data row of it, is in exactly one part."""
    single = [took for took in known.values() if not isinstance(took, dict)]
    average = mean(single) if single else 1.0
    limit = sum(cost(case, known, average) for case in cases) / parts / 2
    units = []
    for case in cases:
        tags = rows.get(case, [])
        long = parts > 1 and len(tags) > 1 and cost(case, known, average) > limit
        units += [f'{case}:{tag}' for tag in tags] if long else [case]
    seconds = [cost(unit, known, average) for unit in units]
    chosen: list[list[int]] = [[] for _ in range(parts)]
    loads = [0.0] * parts
    for index in sorted(range(len(units)), key=lambda i: (-seconds[i], i)):
        least = loads.index(min(loads))
        loads[least] += seconds[index]
        chosen[least].append(index)
    return [[units[index] for index in sorted(part)] for part in chosen]


def data_rows(program: str) -> dict[str, list[str]]:
    """The data rows of each function of the program."""
    listed = subprocess.run([program, '-datatags'], check=True, stdout=subprocess.PIPE, text=True)
    rows: dict[str, list[str]] = {}
    for line in listed.stdout.splitlines():
        if (match := outcomes.QT_TAG.fullmatch(line)) and match[3]:
            rows.setdefault(match[2], []).append(match[3])
    return rows


def main(program: str, part: str) -> int:
    count = int(part.partition('/')[2])
    index = ci_shard.shard_index(part, count)
    known = json.loads(SECONDS.read_text(encoding='utf-8')).get(Path(program).stem, {})
    cases = sys.stdin.read().splitlines()
    print('\n'.join(split(cases, data_rows(program), known, count)[index]))
    return 0


if __name__ == '__main__':
    sys.exit(main(*sys.argv[1:]))
