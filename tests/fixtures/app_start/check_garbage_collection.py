# SPDX-License-Identifier: BSD-3-Clause
"""The app collects no QML garbage while it builds pages in slices (app/src/engine_setup.cpp).

A start of the real app: it builds the pages after Start and then shows two of them. Its engine
names each step of a collection, and its trace says when collections are held back and when a 10 ms
timer runs, so when other work goes on.
"""

from __future__ import annotations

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
        return [shot("start", "project", ["preference:loggingLevel=Debug", "home.start"]),
                shot("structure", "structure", ["appBar.tab.structure", "wait-settled"]),
                shot("project", "project", ["appBar.tab.project", "wait-settled"])];
    }
})
"""


@pytest.mark.skipif(sys.platform != 'linux', reason='the code is the same on every system')
def test_no_collection_runs_while_pages_are_built(tmp_path: Path) -> None:
    walk = tmp_path / 'walk.js'
    walk.write_text(WALK, encoding='utf-8')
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
    # What happened, in order: held, slice-time work, released, and the steps of collections.
    held, holds, slices, steps, resumed = False, 0, 0, [], False
    for line in run.stdout.splitlines():
        if '"event":"collections"' in line:
            held = '"held":true' in line
            holds += held
        elif 'Preparing to execute the' in line:
            if held:
                steps.append(line)
            elif holds:
                resumed = True
        elif held and '"event":"tick"' in line:
            slices += 1
    assert holds, 'nothing held the collections back'
    assert slices > 10, 'the pages were not built in slices'
    assert not steps, 'a collection ran while pages were built'
    assert not held, 'the collections were never let go'
    assert resumed, 'no collection ran after the pages were built'
