# SPDX-License-Identifier: BSD-3-Clause
"""Name the artifact a producer job of this run kept, at the attempt that made it.

    python3 tools/ci/run_artifact.py PREFIX

Producers name their artifacts PREFIX<attempt>. When failed jobs run again, a producer that passed
keeps its earlier attempt, so a consumer cannot name the artifact by its own attempt. This prints
the name with the highest attempt among this run's unexpired artifacts, and fails when there is
none.
"""

from __future__ import annotations

import json
import os
import re
import subprocess
import sys


def newest(names: list[str], prefix: str) -> str:
    """The name PREFIX<n> with the largest n, or ''."""
    found = [
        (int(m[1]), name)
        for name in names
        if (m := re.fullmatch(re.escape(prefix) + r'(\d+)', name))
    ]
    return max(found)[1] if found else ''


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    prefix = sys.argv[1]
    run = f'{os.environ["GITHUB_REPOSITORY"]}/actions/runs/{os.environ["GITHUB_RUN_ID"]}'
    where = f'repos/{run}/artifacts?per_page=100'
    done = subprocess.run(
        ['gh', 'api', '--paginate', '--slurp', where],
        check=True,
        capture_output=True,
        encoding='utf-8',
    )
    names = [
        a['name']
        for page in json.loads(done.stdout)
        for a in page['artifacts']
        if not a['expired']
    ]
    if not (name := newest(names, prefix)):
        print(f'run-artifact: this run kept no {prefix}<attempt>', file=sys.stderr)
        return 1
    print(name)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
