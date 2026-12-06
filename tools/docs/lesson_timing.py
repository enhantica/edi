#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Estimate a learner's time for a lesson's Application steps, from the fast replay's receipts.

    python tools/docs/lesson_timing.py REPLAY.json [REPLAY.json ...] [--words N]
        [--exercise-minutes M] [--skip-setup] [--split-at STEP] [--json]

REPLAY.json is what `capture-gui.sh OUTPUT --docs-script PLAN --docs-replay` writes (edi
ADR-0060). Several files are one lesson of their steps in order, a merge of two lessons;
--skip-setup leaves out the first step of each file after the first (its project opening).
--split-at also gives the time before and from a step, for a split.

Every constant is a published value, never one fitted to our replays:

- reading: 238 words a minute, adult silent reading of English non-fiction (Brysbaert 2019,
  "How many words do we read per minute?", J. Mem. Lang. 109, 104047);
- pointing with a mouse: -0.107 s plus 0.223 s a bit, Fitts's law with the index of difficulty
  log2(D/W + 1) (MacKenzie, Sellen and Buxton 1991, "A comparison of input devices in
  elemental pointing and dragging tasks", CHI '91, mouse pointing);
- a key 0.28 s (an average non-secretary typist), a mouse button press or release 0.1 s, a
  move of the hand between mouse and keyboard 0.40 s, a mental preparation 1.35 s (Card, Moran
  and Newell 1980, "The keystroke-level model for user performance time with interactive
  systems", CACM 23(7)).

A click is a mental preparation, the pointing and a press and release. A target's width is its
visible rectangle along the line the pointer comes in on. A click with no recorded target (an
option chosen in code) takes the pointing of D/W = 8, a planning value, not a measurement. A
wait the learner sits through (a fit) counts as the replay measured it.
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path

READING_WORDS_PER_MINUTE = 238.0
FITTS_A_SECONDS = -0.107
FITTS_B_SECONDS_PER_BIT = 0.223
KEY_SECONDS = 0.28
BUTTON_SECONDS = 0.1
HAND_SECONDS = 0.40
MENTAL_SECONDS = 1.35
UNMEASURED_DISTANCE_OVER_WIDTH = 8.0

# What a learner does; any other action is the walkthrough's own set-up (a theme, a fixture).
CLICK_PREFIXES = ('choose:', 'choose-token:', 'expand:', 'unfold:', 'fold:')
KEY_PREFIXES = ('type:', 'key:', 'fill:')
DEVICES = {'click': 'mouse', 'hover': 'mouse', 'keys': 'keyboard'}


def pointing_seconds(distance: float, width: float) -> float:
    """Fitts's law for a mouse, never below zero for a very short move."""
    if width <= 0:
        raise ValueError('a target needs a width')
    index = math.log2(distance / width + 1.0)
    return max(0.0, FITTS_A_SECONDS + FITTS_B_SECONDS_PER_BIT * index)


def approach_width(rect: list[float], start: list[float]) -> tuple[float, float]:
    """The distance to a rectangle's centre and its width along the line from `start`."""
    x, y, w, h = rect
    if w <= 0 or h <= 0:
        raise ValueError(f'an empty target rectangle {rect}')
    dx, dy = x + w / 2 - start[0], y + h / 2 - start[1]
    distance = math.hypot(dx, dy)
    if distance == 0:
        return 0.0, min(w, h)
    ux, uy = abs(dx) / distance, abs(dy) / distance
    width = min(w / ux if ux > 0 else math.inf, h / uy if uy > 0 else math.inf)
    return distance, width


def keys_of(action: str) -> int:
    """The key presses of a typing action; a key's modifiers are presses too."""
    if action.startswith('type:'):
        return len(action[5:])
    if action.startswith('fill:'):
        return len(action.split('=', 1)[1]) if '=' in action else 0
    return 1 + action[4:].count('+')


def event_kind(event: dict) -> str:
    action = event['action']
    if action.startswith('wait-') and action != 'wait-settled':
        return 'wait'
    if action.startswith(KEY_PREFIXES):
        return 'keys'
    if action.startswith('hover:'):
        return 'hover'
    if action.startswith(CLICK_PREFIXES) or ('target' in event and ':' not in action):
        return 'click'
    return 'setup'


def step_seconds(events: list[dict], hand: list[str]) -> dict:
    """A step's modelled seconds by part; `hand` is the device the hand is on, across steps."""
    parts = dict.fromkeys(('pointing', 'buttons', 'keys', 'hands', 'mental', 'waits'), 0.0)
    for event in events:
        kind = event_kind(event)
        device = DEVICES.get(kind)
        if device is not None:
            if hand[0] not in {device, ''}:
                parts['hands'] += HAND_SECONDS
            hand[0] = device
        if kind in {'click', 'hover'}:
            if 'rect' in event:
                move = approach_width(event['rect'], event['from'])
            else:
                move = (UNMEASURED_DISTANCE_OVER_WIDTH, 1.0)
            parts['pointing'] += pointing_seconds(*move)
        if kind == 'click':
            parts['buttons'] += 2 * BUTTON_SECONDS
            parts['mental'] += MENTAL_SECONDS
        elif kind == 'keys':
            parts['keys'] += KEY_SECONDS * keys_of(event['action'])
            parts['mental'] += MENTAL_SECONDS
        elif kind == 'wait':
            parts['waits'] += event.get('elapsed_ms', 0) / 1000.0
    parts['total'] = sum(parts.values())
    return parts


def load_steps(paths: list[Path], *, skip_setup: bool) -> list[dict]:
    steps = []
    for index, path in enumerate(paths):
        receipt = json.loads(path.read_text(encoding='utf-8'))
        if receipt.get('schema') != 1:
            raise ValueError(f'{path}: not a schema 1 replay receipt')
        own = receipt['steps']
        steps.extend(own[1:] if skip_setup and index > 0 else own)
    return steps


def estimate(steps: list[dict], words: int, exercise_minutes: float) -> dict:
    hand = ['']
    rows = [{'id': step['id'], **step_seconds(step['events'], hand)} for step in steps]
    actions = sum(row['total'] for row in rows) / 60.0
    reading = words / READING_WORDS_PER_MINUTE
    return {
        'steps': rows,
        'action_minutes': actions,
        'reading_minutes': reading,
        'exercise_minutes': exercise_minutes,
        'minutes': actions + reading + exercise_minutes,
    }


def split_minutes(steps: list[dict], at_id: str) -> list[float]:
    """Each part a lesson of its own; the second opens the same project: it keeps step one."""
    ids = [step['id'] for step in steps]
    if at_id not in ids:
        raise ValueError(f'no step {at_id}')
    at = ids.index(at_id)
    first = estimate(steps[:at], 0, 0.0)['action_minutes']
    return [first, estimate(steps[:1] + steps[at:], 0, 0.0)['action_minutes']]


def print_table(result: dict) -> None:
    heads = ('point', 'press', 'keys', 'hand', 'think', 'wait')
    print(f'{"step":40} ' + ' '.join(f'{head:>6}' for head in heads) + f' {"total s":>8}')
    for row in result['steps']:
        values = (row[key] for key in ('pointing', 'buttons', 'keys', 'hands', 'mental', 'waits'))
        print(f'{row["id"]:40} ' + ' '.join(f'{v:6.1f}' for v in values) + f' {row["total"]:8.1f}')
    print(
        f'actions {result["action_minutes"]:.1f} min + reading {result["reading_minutes"]:.1f} '
        f'min + exercises {result["exercise_minutes"]:.1f} min = {result["minutes"]:.1f} min'
    )
    if 'split' in result:
        first, second = result['split']
        print(f'split: actions {first:.1f} min and {second:.1f} min')


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('replays', nargs='+', type=Path)
    parser.add_argument('--words', type=int, default=0, help='the words a learner reads')
    parser.add_argument('--exercise-minutes', type=float, default=0.0, help='practice, minutes')
    parser.add_argument('--skip-setup', action='store_true', help="drop later files' first step")
    parser.add_argument('--split-at', help='also estimate the parts before and from this step')
    parser.add_argument('--json', action='store_true')
    args = parser.parse_args(argv)
    try:
        steps = load_steps(args.replays, skip_setup=args.skip_setup)
        result = estimate(steps, args.words, args.exercise_minutes)
        if args.split_at:
            result['split'] = split_minutes(steps, args.split_at)
    except (OSError, ValueError, KeyError) as error:
        print(f'lesson_timing: {error}', file=sys.stderr)
        return 2
    if args.json:
        print(json.dumps(result, indent=2))
    else:
        print_table(result)
    return 0


if __name__ == '__main__':
    sys.exit(main())
