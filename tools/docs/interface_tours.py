#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Write the app's three tours from the app's own layout, in the order the app shows things.

    python tools/docs/interface_tours.py           # write app/tutorials/tour*.json
    python tools/docs/interface_tours.py --check   # refuse tours that differ or leave a group out

The order comes from app/tutorials/tour-layout.json, which the demo driver's `layout:<page>` action
records from the running app (each page's main-view tabs left to right, its sidebar tabs left to
right, and each tab's groups top to bottom), never from a hand-kept list. The words come
from app/tutorials/tour-texts.json, keyed `<page>|<objectName>`.

- Getting around (tour.json): the workflow tabs, the main view and its charts, the status
  bar, the sidebar's Main and Extra tabs on every page, and the report's Save report button.
- Sidebar in depth (tour-sidebar.json): the Info, Text, Tools and Settings tabs on every
  page, each group in turn.
- Preferences and the assistant (tour-preferences.json): preferences, tooltips, the AI
  assistant, and help and feedback.

Each ends by naming the next.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TUTORIALS = ROOT / 'app/tutorials'
LAYOUT = TUTORIALS / 'tour-layout.json'
TEXTS = TUTORIALS / 'tour-texts.json'
TOURS = {
    'getting-around': TUTORIALS / 'tour.json',
    'sidebar': TUTORIALS / 'tour-sidebar.json',
    'preferences': TUTORIALS / 'tour-preferences.json',
}
# The chart each Analysis main-view tab shows: its card points at the chart, the tab opened first.
CHARTS = {
    'mainArea.tab.structure': 'structure.view',
    'mainArea.tab.pattern': 'chart.view.main',
    'mainArea.tab.measCalc': 'measCalc.chart',
    'mainArea.tab.correlations': 'correlations',
}
# The plot area each of those charts draws in, without its toolbar: what the card points at.
PLOTS = {
    'structure.view': 'structure.view.plot',
    'chart.view.main': 'chart.view.main',
    'measCalc.chart': 'measCalc.points',
    'correlations': 'correlations.grid',
}
TAB_NAMES = {
    'sideBar.tab.basic': ('basic', 'Main'),
    'sideBar.tab.extras': ('extras', 'Extra'),
    'sideBar.tab.info': ('info', 'Info'),
    'sideBar.tab.text': ('text', 'Text'),
    'sideBar.tab.tools': ('tools', 'Tools'),
    'sideBar.tab.settings': ('settings', 'Settings'),
}
# A control off the Main and Extra tabs that the first tour still points at, after a page's tabs:
# the report's Save report button, on its Tools tab.
CONTROLS = {'report': [('report.save', 'tools')]}
HOME_BAR = ['appBar.workflow', 'appBar.button.save', 'appBar.button.undo', 'appBar.button.reset']
HOME_HELP = [
    'home.tutorials',
    'home.documentation',
    'home.changes',
    'home.cite',
    'home.feedback',
    'home.survey',
    'home.about',
]


class Words:
    """The tour texts, noting each key asked for that has none."""

    def __init__(self, texts: dict) -> None:
        self.texts = texts
        self.missing: list[str] = []

    def get(self, *keys: str) -> dict:
        for key in keys:
            if key in self.texts:
                return dict(self.texts[key])
        self.missing.append(keys[0])
        return {'title': keys[0], 'text': keys[0]}


def card(words: Words, page: str, target: str, *keys: str, **extra: object) -> dict:
    found = words.get(*(keys or (f'{page}|{target}',)))
    return {
        'title': found['title'],
        'text': found['text'],
        'page': page,
        'target': target,
        **extra,
    }


def join(titles: list[str]) -> str:
    return titles[0] if len(titles) == 1 else ', '.join(titles[:-1]) + ' and ' + titles[-1]


def group_key(page: str, tab: str, group: str) -> list[str]:
    # A group shown on two tabs (Peak profile on Main, its cutoff on Extra) has a text per tab.
    return [f'{page}|{group}#{TAB_NAMES[tab][0]}', f'{page}|{group}']


def fit_steps(words: Words) -> list[dict]:
    return [
        card(words, 'analysis', 'statusBar.fit.button', check='fit-done'),
        card(words, 'analysis', 'fit.results.ok', check='results-closed'),
    ]


def open_page(words: Words, page: str, coming_from: str) -> dict:
    # Shown on the page the learner is leaving, so opening the next one is still to do.
    found = card(words, page, f'appBar.tab.{page}', check=f'page:{page}')
    found['page'] = coming_from
    return found


def ending(page: str, text: str) -> dict:
    return {'title': 'End of the tour', 'text': text, 'page': page}


def getting_around(layout: dict, words: Words) -> list[dict]:
    # Home first, then Start, which opens Project with the tour's example; the app bar's
    # project buttons are shown there, where the learner can see what they act on.
    home = [card(words, 'home', t) for t in ('appBar.workflow', 'appBar.tab.home')]
    home.append(card(words, 'home', 'home.start', check='page:project'))
    pages = [{'page': 'home', 'steps': home}]
    previous = 'home'
    for entry in layout['pages']:
        page = entry['page']
        steps = [] if page == 'project' else [open_page(words, page, previous)]
        previous = page
        if page == 'analysis':
            steps += fit_steps(words)
            steps += [
                card(words, page, PLOTS[CHARTS[tab]], f'{page}|{CHARTS[tab]}', mainTab=tab)
                for tab in entry['mainTabs']
                if tab in CHARTS
            ]
        else:
            steps += [card(words, page, tab, open=True) for tab in entry['mainTabs']]
        if page == 'project':
            steps += [card(words, page, t, f'home|{t}') for t in HOME_BAR[1:]]
        for side in entry['sideTabs']:
            name, label = TAB_NAMES[side['tab']]
            if name not in {'basic', 'extras'} or not side['groups']:
                continue
            titles = [words.get(*group_key(page, side['tab'], g))['title'] for g in side['groups']]
            steps.append({
                'title': f'{label} tab',
                'text': f'{label} holds {join(titles)}.',
                'page': page,
                'target': side['tab'],
                'open': True,
            })
        steps += [card(words, page, target, tab=tab) for target, tab in CONTROLS.get(page, [])]
        pages.append({'page': page, 'steps': steps})
    pages[-1]['steps'].append(
        ending(
            pages[-1]['page'],
            'Next, the tour **Sidebar in depth** in **Home → Tutorials** shows the Info, Text, '
            'Tools and Settings tabs of every page.',
        )
    )
    return pages


def sidebar(layout: dict, words: Words) -> list[dict]:
    pages = []
    previous = 'home'
    for entry in layout['pages']:
        page = entry['page']
        steps = [open_page(words, page, previous)]
        previous = page
        if page == 'analysis':
            steps += fit_steps(words)
        for side in entry['sideTabs']:
            name, label = TAB_NAMES[side['tab']]
            if name in {'basic', 'extras'}:
                continue
            if name == 'text':
                steps.append(card(words, page, side['tab'], 'tabs|sideBar.tab.text', open=True))
                continue
            for index, group in enumerate(side['groups']):
                found = card(words, page, group, *group_key(page, side['tab'], group), tab=name)
                if index == 0:
                    found['text'] = f'On the **{label}** tab: {found["text"]}'
                steps.append(found)
        pages.append({'page': page, 'steps': steps})
    pages[-1]['steps'].append(
        ending(
            pages[-1]['page'],
            'Next, the tour **Preferences and the assistant** in **Home → Tutorials** shows the '
            "app's preferences, the AI assistant and where to get help.",
        )
    )
    return pages


def preferences(words: Words) -> list[dict]:
    # The tour starts at the preferences, as its title says; the help links follow on Home.
    steps = [
        card(words, 'home', target)
        for target in ('appBar.button.preferences', 'appBar.button.toolTips', 'assistant.toggle')
    ]
    steps += [card(words, 'home', target) for target in HOME_HELP]
    steps.append(
        dict(
            ending(
                'home',
                'That was the last tour. The lessons in **Home → Tutorials** start the learning '
                'path with **1.1. Open, save and find your way**.',
            ),
            target='home.tutorials',
        )
    )
    return [{'page': 'home', 'steps': steps}]


def build() -> tuple[dict[str, str], list[str]]:
    layout = json.loads(LAYOUT.read_text(encoding='utf-8'))
    words = Words(json.loads(TEXTS.read_text(encoding='utf-8')))
    tours = {
        'getting-around': getting_around(layout, words),
        'sidebar': sidebar(layout, words),
        'preferences': preferences(words),
    }
    problems = [f'no text for {key} in {TEXTS.name}' for key in words.missing]
    # Every group the app shows is in a tour: on Main or Extra by its tab, the others one by one.
    toured = {s.get('target') for t in tours.values() for p in t for s in p['steps']}
    for entry in layout['pages']:
        for side in entry['sideTabs']:
            if TAB_NAMES[side['tab']][0] in {'basic', 'extras'}:
                continue
            problems += [
                f'{entry["page"]} {group} is in no tour'
                for group in side['groups']
                if group not in toured
            ]
    written = {
        name: json.dumps({'pages': pages}, indent=2, ensure_ascii=False) + '\n'
        for name, pages in tours.items()
    }
    return written, problems


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args(argv)
    written, problems = build()
    for name, text in written.items():
        path = TOURS[name]
        if args.check:
            if not path.is_file() or path.read_text(encoding='utf-8') != text:
                problems.append(f'{path.relative_to(ROOT)} differs from the layout and texts')
        else:
            path.write_text(text, encoding='utf-8')
    for problem in problems:
        print(f'interface_tours: {problem}', file=sys.stderr)
    if not problems:
        steps = {
            n: sum(len(p['steps']) for p in json.loads(t)['pages']) for n, t in written.items()
        }
        print(f'interface_tours: {steps}')
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
