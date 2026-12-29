# SPDX-License-Identifier: BSD-3-Clause
# ruff: noqa: D103
"""Open and close the small window three times in a row with each way to set its place, and print sizes and exit codes."""

import subprocess
import sys

for program in ('before', 'after'):
    for how in ('none', 'size', 'both'):
        at = ['57', '63', '1006', '700']
        print(f'\n{program}, puts right after making: {how}; asked for {" ".join(at)}')
        for start in (1, 2, 3):
            done = subprocess.run(
                [f'{sys.argv[1]}/{program}.exe', how, *at],
                capture_output=True,
                text=True,
                errors='replace',
                timeout=60,
                check=False,
            )
            lines = done.stdout.splitlines()
            print(
                f'  start {start}: {lines}, exit {done.returncode} ({done.returncode & 0xFFFFFFFF:#x}), '
                f'{done.stderr.count("CreateWindowEx failed")} failed window creations',
                flush=True,
            )
            if lines:
                at = lines[0].split()
