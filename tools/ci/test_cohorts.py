# SPDX-License-Identifier: BSD-3-Clause
"""Whether a test cohort runs on a platform, by tools/ci/test-cohorts.json.

    python3 tools/ci/test_cohorts.py PLATFORM COHORT

Exits 0 when it does, 1 when the file keeps the cohort to other platforms.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

FILE = Path(__file__).with_name('test-cohorts.json')


def runs_on(platform: str, cohort: str) -> bool:
    only = json.loads(FILE.read_text(encoding='utf-8'))['only']
    return cohort not in only or platform in only[cohort]


if __name__ == '__main__':
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        raise SystemExit(2)
    raise SystemExit(0 if runs_on(*sys.argv[1:]) else 1)
