#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Check lesson card targets, download links and fit starts.

    python tools/docs/card_targets.py           # list the group-targeted cards with their text
    python tools/docs/card_targets.py --check   # fail when a card violates a rule below

A card with a control-specific check points at that control (edi ADR-0120). Standalone file
chooser cards have no App target. Files shared, downloaded or attached from a public source
have links. A fit starts in Analysis with Pattern selected.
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
LINK = re.compile(r'\[([^\]]+)\]\(([^)]+)\)')
BARE_DESTINATION = re.compile(r'https?://|\benhantica/edi-data\b')
EXTERNAL_FILE_ACTION = re.compile(r'\b(?:attach|download|share)\b', re.IGNORECASE)
STANDALONE_CHOOSER = re.compile(r'^In the (?:file|folder) dialog that opens\b', re.IGNORECASE)
FILE_NAME = re.compile(
    r'\b[\w.-]+\.(?:cif|edi|zip|xye?|dat|hkl|csv|tsv|pdf|html|ipynb|py|json|txt|npy|npz)\b',
    re.IGNORECASE,
)
CONTROL_TARGETS = {
    'checked': '',
    'example': 'examples.open.',
    'menu-closed': '',
    'pick': '',
    'rows': '',
    'share': 'parameters.shared@',
    'text': '',
    'tick': 'parameters.free@',
    'token': '',
    'unshare': 'parameters.shared@',
    'untick': 'parameters.free@',
}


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
        checks = [clause.strip() for clause in (card.get('check') or '').split(';')]
        manual_fit = bool(FIT_CHECKS.intersection(checks))
        assisted_fit = card.get('target') == 'assistant.send' and re.search(
            r'\bfit\b', card.get('text', ''), re.IGNORECASE
        )
        if manual_fit or assisted_fit:
            fits += 1
            if manual_fit and card.get('target') != 'statusBar.fit.button':
                problems.append(f'{tutorial} step {number}: point at the Fit button')
            if page[1] != 'analysis' or current_tab != 'pattern':
                problems.append(
                    f'{tutorial} step {number}: open Analysis → Pattern before running the fit'
                )
        for check in checks:
            if check.startswith(MAIN_TAB_CHECK):
                current_tab = check.removeprefix(MAIN_TAB_CHECK)
    return fits, problems


def card_problems(card: dict) -> list[str]:
    """Check links in external file instructions and targets named by the card's action."""
    problems = []
    target = card.get('target', '')
    text = card.get('text', '')
    plain = LINK.sub('', text)
    for label, url in LINK.findall(text):
        if not url.lower().startswith(('https://', 'http://')):
            problems.append(f'use a web URL for {label}')
        if '`' in label and FILE_NAME.search(label):
            problems.append('write the linked file name in the card font')
    if BARE_DESTINATION.search(plain):
        problems.append('use a clickable link for the page or download')
    if EXTERNAL_FILE_ACTION.search(f'{card.get("title", "")} {plain}'):
        names = sorted(set(FILE_NAME.findall(plain)))
        if names:
            problems.append(f'use a clickable link for {", ".join(names)}')
    kind, _, argument = (card.get('check') or '').split(';')[0].strip().partition(':')
    if kind in CONTROL_TARGETS:
        expected = CONTROL_TARGETS[kind] + argument.partition('=')[0]
        if target != expected:
            problems.append(f'point at {expected}, the control used by {kind}')
    if target and (
        kind
        in {
            'saved-as',
            'opened',
            'structure-file',
            'saved-structure',
            'saved-experiment',
            'instrument-exported',
            'instrument-file',
        }
        or STANDALONE_CHOOSER.search(plain)
    ):
        problems.append('remove the App target from this file chooser card')
    if target.startswith('workflow.') and card.get('coversTarget'):
        problems.append(f'remove the placeholder target {target}')
    if target == 'assistant.signInPrompt' and 'No assistant connected' not in text:
        problems.append('the sign-in notice is unrelated to the instruction')
    return problems


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args(argv)
    checked = cards()
    listed, wrong = [], []
    fits, destinations = fit_checks(checked)
    for tutorial, number, card in checked:
        target = card.get('target', '')
        location = f'{tutorial} step {number}'
        check = (card.get('check') or '').split(';')[0].strip()
        destinations.extend(f'{location}: {problem}' for problem in card_problems(card))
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
