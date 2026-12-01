#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Estimate every lesson's learner time and write the table (edi ADR-0119).

    python tools/docs/lesson_estimates.py REPLAYS NOTEBOOKS [--out docs/user/lessons/timing.tsv]

REPLAYS is what `tools/docs/replay_plans.py REPLAYS` wrote (`lesson-<id>/replay.json`), NOTEBOOKS
the executed lesson notebooks (`website/run_notebooks.py --lessons`, `lesson-<id>.ipynb`). The
model and its published constants are tools/docs/lesson_timing.py's. Each App step counts as
follows:

- a step the replay ran: its receipts, as lesson_timing reads them;
- a step with no App actions yet: one click with no recorded target (lesson_timing's planning
  value), plus the computation its notebook cell measured when that took over a second (a fit, a
  search), which the learner sits through in the app too.

Reading is the lesson's App page. A lesson is in range at 10 to 25 minutes.
"""

from __future__ import annotations

import argparse
import json
import sys
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/docs'))

import lesson_pages  # noqa: E402 - beside this script
import lesson_timing  # noqa: E402 - beside this script

RANGE_MINUTES = (10.0, 25.0)
WAIT_FLOOR_SECONDS = 1.0
TABLE = ROOT / 'docs/user/lessons/timing.tsv'


def cell_seconds(notebook: Path) -> list[float]:
    """Each code cell's run time after the first (the import), in order."""
    cells = json.loads(notebook.read_text(encoding='utf-8'))['cells']
    times = []
    for cell in cells:
        if cell['cell_type'] != 'code':
            continue
        stamps = cell.get('metadata', {}).get('execution', {})
        start, end = stamps.get('iopub.execute_input'), stamps.get('shell.execute_reply')
        if start is None or end is None:
            times.append(0.0)
            continue
        seconds = datetime.fromisoformat(end) - datetime.fromisoformat(start)
        times.append(seconds.total_seconds())
    return times[1:]


def lesson_steps(record: dict, replays: Path, notebooks: Path) -> tuple[list[dict], int]:
    """The lesson's App steps for lesson_timing, and how many of them the replay ran."""
    receipt = replays / f'lesson-{record["id"]}' / 'replay.json'
    replayed = {}
    if receipt.is_file():
        replayed = {s['id']: s for s in lesson_timing.load_steps([receipt], skip_setup=False)}
    notebook = notebooks / f'lesson-{record["id"]}.ipynb'
    waits = {}
    if notebook.is_file():
        coded = [step['id'] for step in record['steps'] if step.get('python')]
        waits = dict(zip(coded, cell_seconds(notebook), strict=False))
    steps = []
    for step in record['steps']:
        if 'app' not in step.get('interfaces', record['interfaces']):
            continue
        if step['id'] in replayed:
            steps.append(replayed[step['id']])
            continue
        events = [{'action': 'choose:planned'}]
        if waits.get(step['id'], 0.0) > WAIT_FLOOR_SECONDS:
            events.append({'action': 'wait-computation', 'elapsed_ms': waits[step['id']] * 1000})
        steps.append({'id': step['id'], 'events': events})
    return steps, sum(1 for step in steps if step['id'] in replayed)


def table(replays: Path, notebooks: Path) -> str:
    sections, records = lesson_pages.load()
    heads = [
        'lesson',
        'title',
        'app steps',
        'replayed',
        'reading min',
        'action min',
        'wait min',
        'estimate min',
        'record min',
        'in 10-25',
    ]
    rows = [
        '# Estimated learner minutes per lesson (tools/docs/lesson_estimates.py, the model of',
        '# tools/docs/lesson_timing.py). Reading counts the App page as it stands; a step without',
        '# App actions yet counts one planned click. Neither counts looking at a result.',
        '\t'.join(heads),
    ]
    for section in sections:
        for lesson in map(str, section['lessons']):
            record = records[lesson]
            steps, replayed = lesson_steps(record, replays, notebooks)
            words = lesson_pages.words(lesson_pages.page(record, 'app', records))
            result = lesson_timing.estimate(steps, words, 0.0)
            waits = sum(row['waits'] for row in result['steps']) / 60.0
            minutes = result['minutes']
            low, high = RANGE_MINUTES
            fits = 'yes' if low <= minutes <= high else ('below' if minutes < low else 'above')
            rows.append(
                '\t'.join([
                    lesson,
                    record['title'],
                    str(len(steps)),
                    str(replayed),
                    f'{result["reading_minutes"]:.1f}',
                    f'{result["action_minutes"] - waits:.1f}',
                    f'{waits:.1f}',
                    f'{minutes:.1f}',
                    str(record['minutes']),
                    fits,
                ])
            )
    return '\n'.join(rows) + '\n'


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('replays', type=Path)
    parser.add_argument('notebooks', type=Path)
    parser.add_argument('--out', type=Path, default=TABLE)
    args = parser.parse_args(argv)
    args.out.write_text(table(args.replays, args.notebooks), encoding='utf-8')
    print(f'lesson_estimates: wrote {args.out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
