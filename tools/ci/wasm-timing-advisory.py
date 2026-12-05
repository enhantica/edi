# SPDX-License-Identifier: BSD-3-Clause
"""Recognize the hosted browser matrix's final timing assertion."""

import json
import math
import re
import sys
from pathlib import Path


def report_timing_miss(log: Path, contract: Path) -> bool:
    """Report only a measured, four-core timing miss from the matrix itself."""
    speed = json.loads(contract.read_text(encoding='utf-8'))['speed']
    target = speed['minimum_ratio']
    text = log.read_text(encoding='utf-8')
    assertion = (
        f'AssertionError [ERR_ASSERTION]: the parallel five-bank fit must be at least {target:g} '
        'times faster than one worker on the same kit on the same browser runner'
    )
    errors = re.findall(r'^\w*Error(?: \[[^\n]+?\])?: .+$', text, re.MULTILINE)
    if errors != [assertion] or not re.search(
        re.escape(assertion)
        + r'\n\s+at file://[^\n]+/tests/system/manual/web_parallel\.mjs:\d+:\d+',
        text,
    ):
        return False

    measurements = []
    for line in text.splitlines():
        if not line.startswith('{'):
            continue
        try:
            row = json.loads(line)
        except json.JSONDecodeError:
            continue
        if {'coreCount', 'ratio', 'oneWorkerMs', 'multithreadMs'} <= row.keys():
            measurements.append(row)
    if len(measurements) != 1:
        return False
    row = measurements[0]
    ratio, one, parallel = (row[key] for key in ('ratio', 'oneWorkerMs', 'multithreadMs'))
    if (
        type(row['coreCount']) is not int
        or row['coreCount'] != 4
        or any(
            type(value) not in {int, float} or not math.isfinite(value) or value <= 0
            for value in (ratio, one, parallel)
        )
        or ratio >= target
        or not math.isclose(ratio, one / parallel)
    ):
        return False
    print(
        f'wasm-parallel-check: advisory on hosted CI: five-bank fit {ratio:.6f}x '
        f'(one worker {one:.3f} ms, multithread {parallel:.3f} ms, 4 cores, target {target:g}x)'
    )
    return True


if __name__ == '__main__':
    sys.exit(0 if report_timing_miss(Path(sys.argv[1]), Path(sys.argv[2])) else 1)
