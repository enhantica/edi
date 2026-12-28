# SPDX-License-Identifier: BSD-3-Clause
"""The app collects no QML garbage while a workflow page loads (app/src/engine_setup.cpp).

Starts of the real app. Its engine names each step of a collection. Its trace says when collections
are held back and let go, how many pages were loading and ready then, and when a 10 ms timer runs,
so when other work goes on.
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
CLOSED = (
    'shot("start", "project", ["preference:loggingLevel=Debug", "home.start"]), '
    'shot("closed", "home", ["close-project", "wait-settled"])'
)
WORKFLOW_PAGES = 5


def run_app(tmp_path: Path, steps: str) -> list[tuple[str, dict]]:
    """What happened in a start of the app, in order: holds, ticks and steps of collections."""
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
            assert (about['loading'] > 0) is held, 'a hold is not the time in which a page loads'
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


@pytest.mark.skipif(sys.platform != 'linux', reason='the code is the same on every system')
def test_a_closed_project_lets_collections_go(tmp_path: Path) -> None:
    happened = run_app(tmp_path, CLOSED)
    assert happened[last_release(happened)][1]['ready'] < WORKFLOW_PAGES, 'it closed too late'
