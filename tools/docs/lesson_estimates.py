#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Estimate every lesson's and tour's learner time from its cards and write the table (ADR-0119).

    python tools/docs/lesson_estimates.py NOTEBOOKS [--out docs/user/lessons/timing.tsv]

A lesson runs in the app as its cards, one after another (its record's callouts; a tour's steps),
which the walk by Next alone takes to the end. Each card counts, with the published constants of
tools/docs/lesson_timing.py and nothing fitted to our own runs:

- reading its title and text, at Brysbaert's 238 words a minute;
- a card the learner acts on (it has a check): one keystroke-level click, a mental preparation,
  the pointing of D/W = 8 (lesson_timing's planning value) and a press and release, plus a
  keystroke per character of a typed value (Card, Moran and Newell 1980);
- a card that shows a result (a card without a check whose text names numbers): one mental
  preparation per number it asks the learner to find and compare, the keystroke-level model's
  M for a decision (Card, Moran and Newell 1980), on top of reading the card;
- a fit the learner waits for: the time the lesson's notebook measured for the same fit
  (NOTEBOOKS, `website/run_notebooks.py --lessons`), as lesson_timing counts a measured wait.

The total is multiplied by CALIBRATION, 1.0 until learners' own run logs give a measured ratio;
until CALIBRATED is True, no time is shown to learners.
A lesson is in range at 10 to 25 minutes. The introduction card counts once.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/docs'))

import lesson_pages  # noqa: E402 - beside this script
import lesson_timing  # noqa: E402 - beside this script

RANGE_MINUTES = (10.0, 25.0)
# The ratio of learners' measured times to these estimates; 1.0 until run logs give one.
CALIBRATION = 1.0
# Whether CALIBRATION was measured from the owner's runs. Until it is, the estimates stay in
# timing.tsv but the Tutorials list and the lessons page show no time: an unmeasured number
# would read as a real one. Set it to True with the measured CALIBRATION.
CALIBRATED = False
TABLE = ROOT / 'docs/user/lessons/timing.tsv'
INTRODUCTION = ROOT / 'app/tutorials/introduction.json'
TOURS = {
    'interface': ROOT / 'app/tutorials/tour.json',
    'tour-sidebar': ROOT / 'app/tutorials/tour-sidebar.json',
    'tour-preferences': ROOT / 'app/tutorials/tour-preferences.json',
}
TYPED = ('field:', 'text:', 'value:', 'param:', 'cell-a:', 'name-filter:')
# A number the card asks the learner to find: 3.95, 662.673, a negative one or a power of ten.
NUMBER = re.compile(
    r'(?<![\w.])[\u2212-]?\d+(?:[.,]\d+)?(?:\u00d710[\u207b\u2070\u00b9\u00b2\u00b3\u2074-\u2079]+)?'
)
CLICK_SECONDS = (
    lesson_timing.MENTAL_SECONDS
    + lesson_timing.pointing_seconds(lesson_timing.UNMEASURED_DISTANCE_OVER_WIDTH, 1.0)
    + 2 * lesson_timing.BUTTON_SECONDS
)


def reading_seconds(text: str) -> float:
    return lesson_pages.words(text) * 60.0 / lesson_timing.READING_WORDS_PER_MINUTE


def cell_seconds(notebook: Path) -> list[float]:
    """Each code cell's run time after the first (the import), in order."""
    cells = json.loads(notebook.read_text(encoding='utf-8'))['cells']
    times = []
    for cell in cells:
        if cell['cell_type'] != 'code':
            continue
        stamps = cell.get('metadata', {}).get('execution', {})
        start, end = stamps.get('iopub.execute_input'), stamps.get('shell.execute_reply')
        if start and end:
            times.append(
                (datetime.fromisoformat(end) - datetime.fromisoformat(start)).total_seconds()
            )
        else:
            times.append(0.0)
    return times[1:]


def card_seconds(card: dict, wait: float) -> dict[str, float]:
    """One card's seconds by part: reading, acting, reading a result, waiting."""
    parts = {
        'reading': reading_seconds(f'{card.get("title", "")} {card.get("text", "")}'),
        'action': 0.0,
        'result': 0.0,
        'wait': 0.0,
    }
    check = card.get('check') or ''
    # A result card: one without a check, or the fit results closed with OK after reading them.
    if not check or check == 'results-closed':
        found = set(NUMBER.findall(card.get('text', '')))
        parts['result'] = lesson_timing.MENTAL_SECONDS * len(found)
    if not check:
        return parts
    parts['action'] = CLICK_SECONDS
    for part in (p.strip() for p in check.split(';')):
        if part.startswith(TYPED) and '=' in part:
            parts['action'] += lesson_timing.KEY_SECONDS * len(part.split('=', 1)[1])
        elif part.startswith('examples-search:'):
            parts['action'] += lesson_timing.KEY_SECONDS * len(part.split(':', 1)[1])
    if 'fit-done' in check:
        parts['wait'] = wait
    return parts


def estimate(cards: list[tuple[str, dict]], waits: dict[str, float]) -> dict[str, float]:
    intro = json.loads(INTRODUCTION.read_text(encoding='utf-8'))
    total = {'reading': reading_seconds(intro['text']), 'action': 0.0, 'result': 0.0, 'wait': 0.0}
    for step, card in cards:
        for key, value in card_seconds(card, waits.get(step, 0.0)).items():
            total[key] += value
    return {key: value / 60.0 for key, value in total.items()}


def rows(notebooks: Path) -> list[dict]:
    sections, records = lesson_pages.load()
    out = []
    for tour, path in TOURS.items():
        pages = json.loads(path.read_text(encoding='utf-8'))['pages']
        cards = [('', step) for page in pages for step in page['steps']]
        out.append({'id': tour, 'title': tour, 'cards': len(cards), **estimate(cards, {})})
    for section in sections:
        for lesson in map(str, section['lessons']):
            record = records[lesson]
            cards = [(s['id'], c) for s in record['steps'] for c in s.get('callouts', [])]
            waits: dict[str, float] = {}
            notebook = notebooks / f'lesson-{lesson}.ipynb'
            if notebook.is_file():
                coded = [s['id'] for s in record['steps'] if s.get('python')]
                waits = dict(zip(coded, cell_seconds(notebook), strict=False))
            title = lesson_pages.lesson_title(record)
            out.append({
                'id': lesson,
                'title': title,
                'cards': len(cards),
                **estimate(cards, waits),
            })
    return out


def table(notebooks: Path) -> str:
    heads = [
        'id',
        'title',
        'cards',
        'reading min',
        'action min',
        'result min',
        'wait min',
        'model min',
        'calibration',
        'estimate min',
        'in 10-25',
    ]
    lines = [
        '# Estimated learner minutes per lesson and tour, from its cards in the app',
        '# (tools/docs/lesson_estimates.py; constants and sources: tools/docs/lesson_timing.py).',
        '\t'.join(heads),
    ]
    low, high = RANGE_MINUTES
    for row in rows(notebooks):
        model = row['reading'] + row['action'] + row['result'] + row['wait']
        minutes = model * CALIBRATION
        fits = 'yes' if low <= minutes <= high else ('below' if minutes < low else 'above')
        lines.append(
            '\t'.join([
                row['id'],
                row['title'],
                str(row['cards']),
                *(f'{row[k]:.1f}' for k in ('reading', 'action', 'result', 'wait')),
                f'{model:.1f}',
                f'{CALIBRATION:g}',
                f'{minutes:.0f}',
                fits,
            ])
        )
    return '\n'.join(lines) + '\n'


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('notebooks', type=Path)
    parser.add_argument('--out', type=Path, default=TABLE)
    args = parser.parse_args(argv)
    args.out.write_text(table(args.notebooks), encoding='utf-8')
    print(f'lesson_estimates: wrote {args.out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
