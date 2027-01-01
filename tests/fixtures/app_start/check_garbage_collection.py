# SPDX-License-Identifier: BSD-3-Clause
"""The app collects no QML garbage while a workflow page loads (app/src/engine_setup.cpp).

Starts of the real app. Its engine names each step of a collection. Its trace says when collections
are held back and let go, how many pages and tabs were loading and ready then, and when a 10 ms
timer runs, so when other work goes on.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
APP = Path(os.environ.get('EDI_APP', ROOT / 'build/app/app/edi_app'))
WALK = """({
    schema: 2, inputs: "cif-and-data", example: "pd-neut-cwl_y2o3-spodi",
    build: function () {
        function shot(id, page, actions) {
            return {id: id, page: page, description: id, actions: actions, highlights: [],
                    sidebar: "", capture: true};
        }
        return [%s];
    }
})
"""
OPENED = (
    'shot("start", "project", ["preference:loggingLevel=Debug", "home.start"]), '
    'shot("structure", "structure", ["appBar.tab.structure", "wait-settled"]), '
    'shot("project", "project", ["appBar.tab.project", "wait-settled"])'
)
# `capture-now` ends a step without a wait for the pages; `report-open-` names trace their actions.
WHILE_LOADING = (
    'shot("start", "project", ["preference:loggingLevel=Debug", "home.start"]), '
    'shot("report-open-1", "project", ["open-cli-project:pd-neut-cwl_lbco-hrpt", "%s", '
    '"capture-now"]), '
    # A tab is enabled once its page is built, so these two name the pages that are there.
    'shot("settled", "project", ["wait-settled", "wait-enabled:appBar.tab.project", '
    '"wait-enabled:appBar.tab.structure"])'
)
CLOSE = 'close-project'
REPLACE = 'open-cli-project:pd-neut-cwl_hs-hrpt'
WORKFLOW_PAGES = 5
# Without a project only Project and Structure are built, one after the other (ADR-0052).
PAGES_AHEAD = 2
# The Project page's closed tabs, built after it: Extra, Info, Tools and Settings (ADR-0052).
CLOSED_TABS = 4


def run_app(tmp_path: Path, steps: str) -> list[tuple[str, dict]]:
    """What happened in a start of the app, in order: holds, actions, ticks, collection steps."""
    walk = tmp_path / 'walk.js'
    walk.write_text(WALK % steps, encoding='utf-8')
    env = {key: value for key, value in os.environ.items() if not key.startswith(('QV4_', 'XDG_'))}
    env |= dict.fromkeys(('HOME', 'EDI_APP_DATA_DIR', 'XDG_RUNTIME_DIR'), str(tmp_path))
    env |= {
        'EDI_UI_TRACE': '1',
        'QT_LOGGING_RULES': 'qt.qml.gc.stateTransitions=true',
        'QT_QPA_PLATFORM': 'offscreen',
        'QT_QUICK_BACKEND': 'software',
    }
    run = subprocess.run(
        [APP, '--demo', tmp_path / 'images', '--demo-script', walk],
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        errors='replace',
        timeout=60,
        check=False,
    )
    assert run.returncode == 0, run.stdout[-2000:]
    happened = []
    for line in run.stdout.splitlines():
        if '"event":"collections"' in line:
            happened.append(('hold', json.loads(line[line.index('{') :])))
        elif '"event":"demo-action"' in line:
            happened.append(('action', json.loads(line[line.index('{') :])))
        elif '"event":"tick"' in line:
            happened.append(('tick', {}))
        elif 'Preparing to execute the' in line:
            happened.append(('step', {'first': 'MarkStart' in line}))
    return happened


def last_release(happened: list[tuple[str, dict]]) -> int:
    """Checks each hold and gives the place of the last release."""
    held, release = False, None
    for place, (what, about) in enumerate(happened):
        if what == 'hold':
            assert about['held'] is not held
            held = about['held']
            assert not about['given_up'], 'a hold reached its limit'
            loading = about['loading'] + about['tabs_loading']
            assert (loading > 0) is held, 'a hold is not the time in which a page or tab loads'
            assert about['tabs_loading'] + about['tabs_ready'] <= CLOSED_TABS, (
                'more tabs are built than the Project page has closed ones'
            )
            release = place
        else:
            assert not (held and what == 'step'), 'a collection ran while a page was loading'
    assert release is not None, 'nothing held the collections back'
    assert not held, 'the collections were never let go'
    return release


@pytest.mark.skipif(sys.platform != 'linux', reason='the code is the same on every system')
def test_no_collection_runs_while_pages_load(tmp_path: Path) -> None:
    happened = run_app(tmp_path, OPENED)
    release = last_release(happened)
    first = next(place for place, (what, _) in enumerate(happened) if what == 'hold')
    assert sum(what == 'tick' for what, _ in happened[first:release]) > 10, 'no slices'
    assert happened[release][1]['ready'] == WORKFLOW_PAGES, 'let go before the pages were ready'
    # Afterwards a collection goes on in steps: other work runs between two steps of the same one.
    collecting, waited, in_steps = False, False, False
    for what, about in happened[release:]:
        if what == 'step':
            in_steps = in_steps or (collecting and waited and not about['first'])
            collecting, waited = True, False
        elif what == 'tick':
            waited = True
    assert collecting, 'no collection ran after the pages were ready'
    assert in_steps, 'collections run in one go'


def holds_around(happened: list[tuple[str, dict]], action: str) -> tuple[dict, list[dict]]:
    """The last hold or release before an action, and those after it."""
    place = next(at for at, (what, about) in enumerate(happened) if about.get('action') == action)
    before = [about for what, about in happened[:place] if what == 'hold']
    assert before, 'nothing held the collections back before it'
    return before[-1], [about for what, about in happened[place:] if what == 'hold']


@pytest.mark.skipif(sys.platform != 'linux', reason='the code is the same on every system')
def test_a_project_closed_while_its_pages_load_lets_collections_go(tmp_path: Path) -> None:
    happened = run_app(tmp_path, WHILE_LOADING % CLOSE)
    last_release(happened)
    before, after = holds_around(happened, CLOSE)
    assert before['held'] and before['loading'], 'no page was loading when the project closed'
    only_pages_ahead(after)


def only_pages_ahead(after: list[dict]) -> None:
    """After a close nothing is built but Project and Structure, however often collections wait."""
    assert after, 'closing did not let go'
    assert not after[0]['held'], 'closing did not let go first'
    assert after[0]['ready'] < PAGES_AHEAD, 'no page built ahead was left to build'
    for about in after:
        assert about['loading'] + about['ready'] <= PAGES_AHEAD, (
            'a page of the closed project was still built'
        )
    assert [about['held'] for about in after[1:]] == [True, False], (
        'the page built ahead had no single hold of its own'
    )
    assert after[-1]['ready'] == PAGES_AHEAD, 'Project and Structure were not both built ahead'


@pytest.mark.parametrize(
    'after',
    [
        # Experiment of the closed project goes on beside the two pages.
        [(False, 0, 1), (True, 1, 1), (False, 0, 3)],
        [(False, 0, 1), (True, 2, 1), (False, 0, 2)],
        # It goes on after them, with a hold of its own.
        [(False, 0, 1), (True, 1, 1), (False, 0, 2), (True, 1, 2), (False, 0, 3)],
        # Closing lets nothing go.
        [(True, 1, 1), (False, 0, 2)],
    ],
    ids=['beside', 'beside-unfinished', 'after', 'no-release'],
)
def test_a_page_of_the_closed_project_that_goes_on_is_found(
    after: list[tuple[bool, int, int]],
) -> None:
    told = [dict(zip(('held', 'loading', 'ready'), about, strict=True)) for about in after]
    with pytest.raises(AssertionError):
        only_pages_ahead(told)


@pytest.mark.skipif(sys.platform != 'linux', reason='the code is the same on every system')
def test_a_project_opened_while_another_loads_gets_its_own_hold(tmp_path: Path) -> None:
    happened = run_app(tmp_path, WHILE_LOADING % REPLACE)
    last_release(happened)
    before, after = holds_around(happened, REPLACE)
    assert before['held'] and before['loading'], 'no page of the first project was loading'
    assert [about['held'] for about in after] == [False, True, False]
    assert after[0]['ready'] < WORKFLOW_PAGES, 'the first project was ready'
    assert after[-1]['ready'] == WORKFLOW_PAGES, 'let go before the pages were ready'
