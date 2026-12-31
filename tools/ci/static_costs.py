#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Print tools/ci/static-costs.tsv from the logs of a full run's static parts.

    static_costs.py LOG...

Each log is a job log of one `static · Linux · k/n` part. run-clang-tidy prints
`[i/n][Ts] command` for each file; the cost of a file is its longest such time. cppcheck's
wall time is kept from the committed table, since its step does not print per-file times.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

TABLE = Path(__file__).with_name('static-costs.tsv')
LINE = re.compile(r'\[ *\d+/\d+\]\[([0-9.]+)s\] .*?/edi/edi/(\S+?\.(?:cpp|cc|mm))\b')
COLOUR = re.compile(r'\x1b\[[0-9;]*m')


def main(argv: list[str]) -> int:
    """Print the header and cppcheck row of the committed table, then one row per file."""
    if not argv:
        print(__doc__, file=sys.stderr)
        return 2
    costs: dict[str, float] = {}
    for log in argv:
        for line in Path(log).read_text(encoding='utf-8', errors='replace').splitlines():
            match = LINE.search(COLOUR.sub('', line))
            if match:
                costs[match[2]] = max(costs.get(match[2], 0.0), float(match[1]))
    if not costs:
        print('static-costs: no run-clang-tidy timings in these logs', file=sys.stderr)
        return 1
    for line in TABLE.read_text(encoding='utf-8').splitlines():
        if line.startswith(('#', 'cppcheck\t')):
            print(line)
    for name in sorted(costs):
        print(f'{name}\t{round(costs[name])}')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
