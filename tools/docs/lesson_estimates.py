#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Estimate the learner time for each App lesson and tour (ADR-0119).

    python tools/docs/lesson_estimates.py [--check] [--out FILE]

The checked-in measurements come from lesson_timing_inputs.py. Recorded pointer moves
use Fitts's law between the centres of consecutive measured action targets. With no
matching geometry, use the planning distance/width ratio in lesson_timing.py. Fit wait
estimates use the elapsed time of the matching executed notebook fit cell when available.
These times include any other work in that cell and can differ from an App fit. Missing
waits are counted separately from the estimated duration.

Count the time to read, act, read results and practise the movements the cards ask for,
including ungated chart gestures. A learner progresses through the cards with Next.
Use the published reading and keystroke-level constants in lesson_timing.py. The model
is uncalibrated until a learner's actual run is available. The tour and lesson estimates
are kept out of the learner-facing catalogue until then.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

import lesson_pages
import lesson_timing
from lesson_timing_inputs import MEASUREMENTS, fingerprint, move_id

ROOT = Path(__file__).resolve().parents[2]
RANGE_MINUTES = (10.0, 25.0)
CALIBRATION = 1.0
CALIBRATED = False
TABLE = ROOT / 'docs/user/lessons/timing.tsv'
EXCEPTIONS = ROOT / 'docs/user/lessons/timing-exceptions.tsv'
INTRODUCTION = ROOT / 'app/tutorials/introduction.json'
TYPED = ('field:', 'text:', 'value:', 'param:', 'cell-a:', 'name-filter:')
NUMBER = re.compile(
    r'(?<![\w.])[\u2212-]?\d+(?:[.,]\d+)?(?:\u00d710[\u207b\u2070\u00b9\u00b2\u00b3\u2074-\u2079]+)?'
)
PRACTICE = re.compile(r'(?:^|[.!?;]\s+|, and\s+)(drag|zoom|use the wheel)\b', re.IGNORECASE)
PRESS = lesson_timing.MENTAL_SECONDS + 2 * lesson_timing.BUTTON_SECONDS
DEFAULT_MOVE = lesson_timing.pointing_seconds(lesson_timing.UNMEASURED_DISTANCE_OVER_WIDTH, 1)


def reading_seconds(text: str) -> float:
    return lesson_pages.words(text) * 60.0 / lesson_timing.READING_WORDS_PER_MINUTE


def practice_seconds(text: str) -> float:
    """A scroll or drag, using planning geometry when no pointer trajectory was measured."""
    return sum(
        PRESS + DEFAULT_MOVE * (2 if gesture.lower() == 'drag' else 1)
        for gesture in PRACTICE.findall(text)
    )


def typed_characters(check: str) -> int:
    count = 0
    for part in (entry.strip() for entry in check.split(';')):
        if part.startswith(TYPED) and '=' in part:
            count += len(part.split('=', 1)[1])
        elif part.startswith('examples-search:'):
            count += len(part.split(':', 1)[1])
    return count


def card_seconds(card: dict, rect: list[float] | None, start: list[float] | None) -> dict:
    """Separate the time spent on card content from its control and Next."""
    text = card.get('text', '')
    check = card.get('check') or ''
    parts = {
        'reading': reading_seconds(f'{card.get("title", "")} {text}'),
        'action': PRESS + DEFAULT_MOVE,
        'practice': practice_seconds(text) if not check else 0.0,
        'result': 0.0,
        'targets': 0,
        'measured moves': 0,
    }
    if not check or check == 'results-closed':
        parts['result'] = lesson_timing.MENTAL_SECONDS * len(set(NUMBER.findall(text)))
    if check:
        measured = rect is not None and start is not None
        movement = (
            lesson_timing.pointing_seconds(*lesson_timing.approach_width(rect, start))
            if measured
            else DEFAULT_MOVE
        )
        parts['action'] += PRESS + movement
        parts['targets'] = 1
        parts['measured moves'] = int(measured)
        if count := typed_characters(check):
            parts['action'] += count * lesson_timing.KEY_SECONDS + 2 * lesson_timing.HAND_SECONDS
    return parts


def estimate(cards: list[tuple[str, dict]], rectangles: dict, fit_seconds: dict) -> dict:
    intro = json.loads(INTRODUCTION.read_text(encoding='utf-8'))
    total = card_seconds(intro, None, None)
    previous = {}
    start = None
    waited = set()
    total['wait'] = 0.0
    total['unmeasured waits'] = 0
    for step, card in cards:
        rect = rectangles.get(move_id(previous, card))
        for key, value in card_seconds(card, rect, start).items():
            total[key] += value
        if card.get('check'):
            start = [rect[0] + rect[2] / 2, rect[1] + rect[3] / 2] if rect else None
        if 'fit-done' in (card.get('check') or '').replace(' ', '').split(';'):
            if step in fit_seconds and step not in waited:
                total['wait'] += fit_seconds[step]
                waited.add(step)
            else:
                total['unmeasured waits'] += 1
        previous = card
    for key in ('reading', 'action', 'practice', 'result', 'wait'):
        total[key] /= 60.0
    return total


def rows(measurements: dict) -> list[dict]:
    sections, records = lesson_pages.load()
    rectangles = measurements['target rectangles']
    waits = measurements['fit cell seconds']
    out = []
    tutorials = INTRODUCTION.parent
    manifest = json.loads((tutorials / 'manifest.json').read_text(encoding='utf-8'))
    for entry in manifest['tutorials']:
        if entry['id'].startswith('lesson-'):
            continue
        path = tutorials / entry['tour']
        pages = json.loads(path.read_text(encoding='utf-8'))['pages']
        cards = [('', card) for page in pages for card in page['steps']]
        out.append({
            'id': entry['id'],
            'title': entry['title'],
            'cards': len(cards),
            **estimate(cards, rectangles.get(entry['id'], {}), {}),
        })
    for section in sections:
        for lesson in map(str, section['lessons']):
            record = records[lesson]
            cards = [
                (step['id'], card) for step in record['steps'] for card in step.get('callouts', [])
            ]
            if not cards:
                raise ValueError(f'{lesson} has no App cards to time')
            code = {
                step['id']: fingerprint(step['python'].strip())
                for step in record['steps']
                if step.get('python')
            }
            fit_seconds = {
                step: seconds
                for step, (signature, seconds) in waits.get(lesson, {}).items()
                if signature == code.get(step)
            }
            out.append({
                'id': lesson,
                'title': lesson_pages.lesson_title(record),
                'cards': len(cards),
                **estimate(cards, rectangles.get(lesson, {}), fit_seconds),
            })
    return out


def exception_ids(path: Path) -> set[str]:
    """The known sizing exceptions, recorded in groups that share a reason."""
    exceptions = set()
    for line in path.read_text(encoding='utf-8').splitlines():
        if line.startswith('#') or not line:
            continue
        group, _, reason = line.partition('\t')
        if not reason.strip():
            raise ValueError(f'no reason for the sizing exceptions {group}')
        for lesson in group.split():
            if lesson in exceptions:
                raise ValueError(f'{lesson} has two sizing exceptions')
            exceptions.add(lesson)
    return exceptions


def table(measurements: dict, exceptions: set[str]) -> str:
    fields = ('reading', 'action', 'result', 'wait', 'practice')
    heads = [
        'id',
        'title',
        'cards',
        *(f'{part} min' for part in fields[:4]),
        'model min',
        'calibration',
        'estimate min',
        'in 10-25',
        'practice min',
        'target moves',
        'measured moves',
        'unmeasured fits',
    ]
    lines = [
        '# Estimated learner minutes per lesson and tour, from its App cards',
        '# Cards excludes the introduction, which counts once towards reading and Next.',
        '# Constants: tools/docs/lesson_timing.py. Recorded inputs: timing-inputs.json.',
        '# Uncalibrated. Excludes unmeasured waits and any work outside the App.',
        '# Out-of-band lessons are recorded in timing-exceptions.tsv.',
        '\t'.join(heads),
    ]
    low, high = RANGE_MINUTES
    out_of_band = set()
    for row in rows(measurements):
        total = sum(row[field] for field in fields)
        minutes = total * CALIBRATION
        in_band = low <= minutes <= high
        band = 'yes' if in_band else ('below' if minutes < low else 'above')
        if not in_band and row['id'][0].isdigit():
            out_of_band.add(row['id'])
        lines.append(
            '\t'.join([
                row['id'],
                row['title'],
                str(row['cards']),
                *(f'{row[field]:.1f}' for field in fields[:4]),
                f'{total:.1f}',
                f'{CALIBRATION:g}',
                f'{minutes:.0f}',
                band,
                f'{row["practice"]:.2f}',
                str(row['targets']),
                str(row['measured moves']),
                str(row['unmeasured waits']),
            ])
        )
    if missing := sorted(out_of_band - exceptions):
        raise ValueError('lessons outside 10-25 minutes lack an exception: ' + ', '.join(missing))
    if stale := sorted(exceptions - out_of_band):
        raise ValueError('lessons have stale sizing exceptions: ' + ', '.join(stale))
    return '\n'.join(lines) + '\n'


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('--check', action='store_true')
    parser.add_argument('--out', type=Path, default=TABLE)
    args = parser.parse_args(argv)
    try:
        measurements = json.loads(MEASUREMENTS.read_text(encoding='utf-8'))
        expected = table(measurements, exception_ids(EXCEPTIONS))
    except (OSError, ValueError, KeyError) as error:
        print(f'lesson_estimates: {error}', file=sys.stderr)
        return 2
    if args.check:
        if not args.out.is_file() or args.out.read_text(encoding='utf-8') != expected:
            print('lesson_estimates: timing.tsv differs from the lessons and tours')
            return 1
    else:
        args.out.write_text(expected, encoding='utf-8')
    print(f'lesson_estimates: {"checked" if args.check else "wrote"} {args.out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
