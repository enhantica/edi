#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Check for overly broad card targets and download text without links.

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
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TUTORIALS = ROOT / 'app/tutorials'
# Checks about the group itself: opening it, or the page it is on.
GROUP_CHECKS = ('open:', 'page:', 'shown:')
FIT_CHECKS = {'fit-done', 'fitted', 'fit-started', 'fit-running'}
MAIN_TAB_CHECK = 'open:mainArea.tab.'
LINK = re.compile(r'\[[^\]]+\]\((?:https?://)?[^)]+\)')
BARE_DESTINATION = re.compile(r'https?://|\benhantica/edi-data\b')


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


def fit_checks(steps: list[tuple[str, int, dict]]) -> tuple[int, list[str]]:
    previous_page, current_tab = None, 'pattern'
    fits, problems = 0, []
    for tutorial, number, card in steps:
        page = (tutorial, card.get('page'))
        if previous_page != page:
            current_tab = 'pattern'
        previous_page = page
        check = (card.get('check') or '').split(';')[0].strip()
        if card.get('target') == 'statusBar.fit.button' and check in FIT_CHECKS:
            fits += 1
            if page[1] != 'analysis' or current_tab != 'pattern':
                problems.append(
                    f'{tutorial} step {number}: open Analysis → Pattern before running the fit'
                )
        if check.startswith(MAIN_TAB_CHECK):
            current_tab = check.removeprefix(MAIN_TAB_CHECK)
    return fits, problems


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args(argv)
    checked = cards()
    listed, wrong = [], []
    fits, destinations = fit_checks(checked)
    for tutorial, number, card in checked:
        target = card.get('target', '')
        text = card.get('text', '')
        plain = LINK.sub('', text)
        location = f'{tutorial} step {number}'
        check = (card.get('check') or '').split(';')[0].strip()
        if BARE_DESTINATION.search(plain):
            destinations.append(f'{location}: use a clickable link for the page or download')
        if target.startswith('workflow.') and card.get('coversTarget'):
            destinations.append(f'{location}: remove the placeholder target {target}')
        if target == 'assistant.signInPrompt' and 'No assistant connected' not in text:
            destinations.append(f'{location}: the sign-in notice is unrelated to the instruction')
        if not target.startswith('group.'):
            continue
        text = card.get('text', '')[:120]
        line = f'{tutorial} step {number}: {target} ({check or "no check"}): {text}'
        listed.append(line)
        if check and not check.startswith(GROUP_CHECKS):
            wrong.append(line)
    if not args.check:
        print('\n'.join(listed))
    for line in wrong:
        print(f'card_targets: a group target for an action: {line}', file=sys.stderr)
    for line in destinations:
        print(f'card_targets: {line}', file=sys.stderr)
    count = f'{len(listed)} cards point at a group, {len(wrong)} of them for an action'
    print(
        f'card_targets: {len(checked)} cards checked, {fits} fit starts, '
        f'{count}, {len(destinations)} other findings'
    )
    return 1 if args.check and (wrong or destinations) else 0


if __name__ == '__main__':
    sys.exit(main())
