#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Replay the app's documentation walkthroughs fast and print each one's estimated learner time.

    pixi run -e app python tools/docs/replay_plans.py OUTPUT [PLAN.js ...]

Without plans, the app's own walkthroughs in `app/docs`. Each runs through
`tools/docs/capture-gui.sh OUTPUT/<plan> --docs-script PLAN --docs-replay` (edi ADR-0060), its
receipts in OUTPUT/<plan>/replay.json; the run fails on the first walkthrough that does not
finish. The estimate is tools/docs/lesson_timing.py's, without reading time.
"""

from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/docs'))

import lesson_timing  # noqa: E402

PLANS = (ROOT / 'app/docs/y2o3-spodi.js', ROOT / 'app/docs/workflow-reference.js')


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('output', type=Path)
    parser.add_argument('plans', nargs='*', type=Path)
    args = parser.parse_args(argv)
    for plan in args.plans or PLANS:
        folder = args.output / plan.stem
        # The capture tool refuses a folder holding an earlier run.
        shutil.rmtree(folder, ignore_errors=True)
        command = ['bash', str(ROOT / 'tools/docs/capture-gui.sh'), str(folder)]
        result = subprocess.run(
            [*command, '--docs-script', str(plan), '--docs-replay'], cwd=ROOT, check=False
        )
        if result.returncode != 0:
            print(f'replay_plans: {plan.name} failed ({result.returncode})', file=sys.stderr)
            return 1
        steps = lesson_timing.load_steps([folder / 'replay.json'], skip_setup=False)
        minutes = lesson_timing.estimate(steps, 0, 0.0)['action_minutes']
        print(f'replay_plans: {plan.name}: {len(steps)} steps, actions {minutes:.1f} min')
    return 0


if __name__ == '__main__':
    sys.exit(main())
