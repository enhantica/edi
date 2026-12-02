#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""List the cards that point at a sidebar group; refuse one whose step acts on a control in it.

    python tools/docs/card_targets.py           # list the group-targeted cards with their text
    python tools/docs/card_targets.py --check   # fail on a group target of a step that acts

A card points at exactly the control its text names (edi ADR-0120). A group is the target only
when the step is about the group itself: it opens it (`open:`), or the card only shows it (no
check). A card that asks the learner to click, tick, type or choose, with a group as its target,
points at the wrong thing. Cards come from the lessons (app/tutorials/lessons/*.json), the tours
(app/tutorials/tour*.json) and the case tutorials (app/tutorials/manifest.json).
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TUTORIALS = ROOT / 'app/tutorials'
# Checks about the group itself: opening it, or the page it is on.
GROUP_CHECKS = ('open:', 'page:', 'shown:')


def cards() -> list[tuple[str, int, dict]]:
    out = []
    files = sorted(TUTORIALS.glob('lessons/*.json')) + sorted(TUTORIALS.glob('tour*.json'))
    for path in files:
        data = json.loads(path.read_text(encoding='utf-8'))
        if 'pages' not in data:
            continue
        steps = [s for page in data['pages'] for s in page.get('steps', [])]
        out += [(path.stem, n, s) for n, s in enumerate(steps, start=1)]
    manifest = json.loads((TUTORIALS / 'manifest.json').read_text(encoding='utf-8'))
    for entry in manifest['tutorials']:
        out += [(entry['id'], n, s) for n, s in enumerate(entry.get('steps', []), start=1)]
    return out


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args(argv)
    listed, wrong = [], []
    for tutorial, number, card in cards():
        target = card.get('target', '')
        if not target.startswith('group.'):
            continue
        check = (card.get('check') or '').split(';')[0].strip()
        text = card.get('text', '')[:120]
        line = f'{tutorial} step {number}: {target} ({check or "no check"}): {text}'
        listed.append(line)
        if check and not check.startswith(GROUP_CHECKS):
            wrong.append(line)
    if not args.check:
        print('\n'.join(listed))
    for line in wrong:
        print(f'card_targets: a group target for an action: {line}', file=sys.stderr)
    count = f'{len(listed)} cards point at a group, {len(wrong)} of them for an action'
    print(f'card_targets: {count}')
    return 1 if args.check and wrong else 0


if __name__ == '__main__':
    sys.exit(main())
