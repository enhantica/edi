# SPDX-License-Identifier: BSD-3-Clause
"""The app itself finishes each QML garbage collection in one run (app/src/engine_setup.hpp).

The test programs set this for themselves, so only a start of the real app shows that it does. The
app builds the Project page after Start, its engine names each step of a collection, and a 10 ms
timer shows other work in between.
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
        return [{
            id: "start", page: "project", description: "start", highlights: [], sidebar: "",
            capture: true, actions: ["preference:loggingLevel=Debug", "home.start"]
        }];
    }
})
"""


def _interrupted(folder: Path, limit: str | None) -> list[bool]:
    """Whether other work ran inside each whole collection of one start."""
    walk = folder / 'walk.js'
    walk.write_text(WALK, encoding='utf-8')
    env = {key: value for key, value in os.environ.items() if not key.startswith(('QV4_', 'XDG_'))}
    env |= dict.fromkeys(('HOME', 'EDI_APP_DATA_DIR', 'XDG_RUNTIME_DIR'), str(folder))
    env |= {
        'EDI_UI_TRACE': '1',
        'QT_LOGGING_RULES': 'qt.qml.gc.stateTransitions=true',
        'QT_QPA_PLATFORM': 'offscreen',
        'QT_QUICK_BACKEND': 'software',
    }
    if limit is not None:
        env['QV4_GC_TIMELIMIT'] = limit
    run = subprocess.run(
        [APP, '--demo', folder / 'images', '--demo-script', walk],
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        errors='replace',
        timeout=60,
        check=False,
    )
    assert run.returncode == 0, run.stdout[-2000:]
    found, inside = [], None
    for line in run.stdout.splitlines():
        if 'Preparing to execute the MarkStart state' in line:
            inside = False
        elif inside is not None and '"event":"tick"' in line:
            inside = True
        elif inside is not None and 'Transitioning to the Invalid state' in line:
            found.append(inside)
            inside = None
    assert found, 'no whole collection was seen'
    return found


@pytest.mark.skipif(sys.platform != 'linux', reason='the setting is the same code on every system')
def test_no_other_work_runs_inside_a_collection(tmp_path: Path) -> None:
    assert not any(_interrupted(tmp_path, None))


@pytest.mark.skipif(sys.platform != 'linux', reason='the setting is the same code on every system')
def test_a_limit_of_one_millisecond_lets_other_work_in(tmp_path: Path) -> None:
    assert any(_interrupted(tmp_path, '1'))
