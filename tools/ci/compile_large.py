#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Compile edi's largest C++ files before the rest of a configured Ninja build, two at a time.

    python tools/ci/compile_large.py BUILD_FOLDER [TARGET ...] [--keep-going]

The compiler needs several GB of memory for each of them. A build that starts them all together
needs more than a hosted runner has (16 GB), and the machine then stops the job. Every script that
compiles edi's core or its app runs this between `cmake -S` and `cmake --build`, with the targets
it builds, so the list is kept here only. The objects are those of the build itself: nothing is
compiled twice, and nothing the targets do not need.

With --keep-going every file is tried and a failure is left to the build that follows, which
meets it again and reports it.
"""

from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
JOBS = 2
# A file belongs here when its compile takes about 2.5 GB or more, by /usr/bin/time -v.
LARGE = (
    'core/src/adapter.cpp',  # 4.5 GB
    'core/src/fit_job.cpp',  # 2.7
    'core/src/fit_sequence.cpp',  # 2.6
    'core/src/io.cpp',  # 2.8
    'lib/src/bindings.cpp',  # 3.7
    'app/src/app_info.cpp',  # 2.9
    'app/src/assistant_view_model.cpp',  # 3.7
    'app/src/demo_driver.cpp',  # 3.5
    'app/src/project_view_model.cpp',  # 4.4
    'app/src/session.cpp',  # 2.6
)


def ninja_of(build: Path) -> str:
    """The Ninja that CMake configured this build with."""
    cache = (build / 'CMakeCache.txt').read_text(encoding='utf-8', errors='replace')
    found = re.search(r'^CMAKE_MAKE_PROGRAM:[A-Z]+=(.+)$', cache, re.MULTILINE)
    return found[1].strip() if found else 'ninja'


def large_objects(inputs: str) -> list[str]:
    """The objects of the large files among a target's inputs, as Ninja names them."""
    ends = tuple(f'/{Path(name).name}{suffix}' for name in LARGE for suffix in ('.o', '.obj'))
    lines = {line.strip() for line in inputs.splitlines()}
    return sorted(line for line in lines if line.replace('\\', '/').endswith(ends))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n', 1)[0])
    parser.add_argument('build', type=Path)
    parser.add_argument('targets', nargs='*', default=['all'])
    parser.add_argument('--keep-going', action='store_true')
    args = parser.parse_args()
    gone = [name for name in LARGE if not (ROOT / name).is_file()]
    if gone:
        print(f'compile-large: no such file, correct the list: {", ".join(gone)}', file=sys.stderr)
        return 1
    ninja = [ninja_of(args.build), '-C', str(args.build)]
    inputs = subprocess.check_output(
        [*ninja, '-t', 'inputs', *(args.targets or ['all'])],
        text=True,
        encoding='utf-8',
        errors='replace',
    )
    objects = large_objects(inputs)
    if not objects:
        print('compile-large: none of the large files is in these targets')
        return 0
    print(f'compile-large: {len(objects)} large files first, {JOBS} at a time', flush=True)
    jobs = min(JOBS, int(os.environ.get('CMAKE_BUILD_PARALLEL_LEVEL') or JOBS))
    going = ['-k', '0'] if args.keep_going else []
    done = subprocess.run([*ninja, '-j', str(jobs), *going, *objects], check=False).returncode
    return 0 if args.keep_going else done


if __name__ == '__main__':
    sys.exit(main())
