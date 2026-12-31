# SPDX-License-Identifier: BSD-3-Clause
"""A sign the output cannot write never makes a command of ``python -m edi`` fail.

Windows gives redirected output the system's code page. cp1252 has no theta.
"""

import os
import runpy
import subprocess
import sys
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[1]
FIXTURE = ROOT / 'tests/fixtures/fit_quality/joint_fit_record_repro.py'
POWDER = ROOT / 'tests/fixtures/projects/pd-neut-cwl_y2o3-spodi/project'


def _run(*arguments):
    return subprocess.run(
        [sys.executable, '-m', 'edi', *map(str, arguments)],
        env=os.environ | {'PYTHONUTF8': '0', 'PYTHONIOENCODING': 'cp1252'},
        capture_output=True,
        timeout=60,
        check=False,
    )


@pytest.fixture
def project(tmp_path):
    folder = tmp_path / 'scan 2θ'
    folder.mkdir()
    runpy.run_path(str(FIXTURE))['_write_project'](folder, {'east': (8, 8, 12, 12)})
    (folder / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type single\n', 'utf-8'
    )
    return folder


def test_an_undo_that_was_saved_is_not_reported_as_failed(project):
    opened = edi.Project.load(str(project))
    opened.fit()
    opened.save()
    done = _run('undo', project, '--report', 'human')
    assert done.returncode == 0, done.stderr
    assert b'scan 2\\u03b8' in done.stdout
    assert edi.Project.load(str(project))._undo_fit()[1], 'the undo was saved'


def test_a_copy_is_saved_under_such_a_name(project):
    output = project.with_name('copy 2θ')
    done = _run('fit', project, '--output', output)
    assert done.returncode == 0, done.stderr
    assert (output / 'project.edi').is_file()


def test_a_table_with_such_a_sign_is_written():
    structure = next((POWDER / 'structures').glob('*.edi')).stem
    experiment = next((POWDER / 'experiments').glob('*.edi')).stem
    done = _run('magnetic', 'peaks', POWDER, '--parent', structure, '--experiment', experiment)
    assert done.returncode == 0, done.stderr
    assert done.stdout.startswith(b'Index\t2\\u03b8 (deg)\t')
