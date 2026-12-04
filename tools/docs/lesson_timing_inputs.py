#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Import pointing geometry and fit waits from existing app walks and executed notebooks."""

from __future__ import annotations

import argparse
import hashlib
import json
import re
from datetime import datetime
from pathlib import Path

from lesson_pages import load

MEASUREMENTS = Path(__file__).resolve().parents[2] / 'docs/user/lessons/timing-inputs.json'
PROTECTED = re.compile(r'^edi_app --demo: card-protected (\S+) (\d+) (\[.*\])$')
ANCHOR = re.compile(r'id="(step-\d+)"')
FIT = re.compile(r'\.fit\s*\(')


def fingerprint(value: str) -> str:
    """An identity for an interaction or authored source, excluding cell metadata."""
    return hashlib.sha256(value.encode()).hexdigest()[:16]


def move_id(previous: dict, card: dict) -> str:
    """Identify a pointing action in the context in which its control is revealed."""
    fields = ('page', 'tab', 'view', 'target', 'check')
    return fingerprint(
        json.dumps([[item.get(field) for field in fields] for item in (previous, card)])
    )


def source_text(cell: dict) -> str:
    """Notebook sources can be stored as a single string or a list of lines."""
    source = cell['source']
    return ''.join(source) if isinstance(source, list) else source


def protected_rectangles(log: Path, tutorial: str) -> dict[int, dict[str, list[float]]]:
    rectangles = {}
    if not log.is_file():
        return rectangles
    for line in log.read_text(encoding='utf-8').splitlines():
        if (match := PROTECTED.fullmatch(line)) and match[1] == tutorial:
            rectangles[int(match[2])] = {
                name: [round(value, 1) for value in rect]
                for name, *rect in json.loads(match[3])
                if rect[2] > 0 and rect[3] > 0
            }
    return rectangles


def read_walk(walk: Path, tutorials: Path) -> dict[str, dict[str, list[float]]]:
    """Take a named target from its card or where the prior card kept it clear."""
    manifest = json.loads((tutorials / 'manifest.json').read_text(encoding='utf-8'))
    geometry = {}
    for number, entry in enumerate(manifest['tutorials'], start=1):
        key = entry['id']
        pages = json.loads((tutorials / entry['tour']).read_text(encoding='utf-8'))['pages']
        cards = [card for page in pages for card in page['steps']]
        rectangles = protected_rectangles(walk / str(number) / 'walk.log', key)
        moves = {}
        previous = {}
        for index, card in enumerate(cards, start=1):
            target = card.get('target', '')
            rect = rectangles.get(index, {}).get(target)
            if rect is None and previous.get('page') == card.get('page'):
                rect = rectangles.get(index - 1, {}).get(target)
            if rect is not None and card.get('check'):
                moves[move_id(previous, card)] = rect
            previous = card
        if moves:
            geometry[key.removeprefix('lesson-')] = moves
    return geometry


def read_notebook(path: Path, record: dict) -> dict[str, list]:
    """Use only the executed fit cell whose step anchor and code match the record."""
    code = {step['id']: step.get('python', '').strip() for step in record['steps']}
    notebook = json.loads(path.read_text(encoding='utf-8'))
    waits = {}
    step_id = None
    for cell in notebook['cells']:
        source = source_text(cell).strip()
        if cell['cell_type'] == 'markdown':
            if match := ANCHOR.search(source):
                step_id = match[1]
        elif cell['cell_type'] == 'code' and FIT.search(source) and code.get(step_id) == source:
            stamps = cell.get('metadata', {}).get('execution', {})
            start, end = stamps.get('iopub.execute_input'), stamps.get('shell.execute_reply')
            if not start or not end:
                continue
            if any(output['output_type'] == 'error' for output in cell.get('outputs', [])):
                continue
            seconds = (datetime.fromisoformat(end) - datetime.fromisoformat(start)).total_seconds()
            if seconds > 0:
                waits[step_id] = [fingerprint(source), round(seconds, 3)]
    return waits


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--walk', required=True, type=Path)
    parser.add_argument('--walk-revision', required=True)
    parser.add_argument('--walk-size', nargs=2, required=True, type=int)
    parser.add_argument('--tutorials', required=True, type=Path)
    parser.add_argument('--notebooks', required=True, type=Path)
    parser.add_argument('--out', default=MEASUREMENTS, type=Path)
    args = parser.parse_args()
    _, records = load()
    waits = {}
    for lesson, record in records.items():
        path = args.notebooks / f'lesson-{lesson}.ipynb'
        if path.is_file() and (observed := read_notebook(path, record)):
            waits[lesson] = observed
    data = {
        'walk revision': args.walk_revision,
        'walk size': args.walk_size,
        'target rectangles': read_walk(args.walk, args.tutorials),
        'fit cell seconds': waits,
    }
    args.out.write_text(json.dumps(data, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
