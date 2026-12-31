"""Undo follows the fit in memory and its two reports on disk."""

import os
import shutil
import stat
import subprocess
import sys
import time

import pytest

from tests.system.app.test_release_application_behavior import (
    ROOT,
    release_case_invocation,
    run_release_case,
)

REPORTS = ('results.csv', 'results_experiments.csv')
LBCO = ROOT / 'docs/user/cli/pd-neut-cwl_lbco-hrpt/project'
SCAN = ROOT / 'tests/fixtures/correlations/scan-sequential'


def fit_project(tmp_path):
    root = tmp_path / 'project'
    shutil.copytree(LBCO, root)
    settings = root / 'analysis/analysis.edi'
    # Two short accepted iterations take different numerical steps from the authored start.
    settings.write_text(settings.read_text() + '\n_minimizer.max_iterations 1\n')
    return root


@pytest.mark.parametrize(
    'case',
    [
        'undo_first_fit_removes_both_tables',
        'two_fits_restore_their_own_tables',
        'saved_fit_undo_only_retires_tables_on_save',
    ],
)
def test_history_restores_the_actual_fit_tables(tmp_path, case):
    fit_project(tmp_path)
    run_release_case(tmp_path, 'undo_fit_tables', 'UndoFitTables', f'test_{case}')


def test_scan_result_files_are_outside_fit_table_undo(tmp_path):
    shutil.copytree(SCAN, tmp_path / 'project')
    run_release_case(
        tmp_path, 'undo_fit_tables', 'UndoFitTables', 'test_scan_tables_survive_history'
    )


@pytest.mark.skipif(
    os.name == 'nt' or os.geteuid() == 0,
    reason='The fixture needs enforced POSIX write permissions',
)
def test_undo_warns_when_the_fit_tables_cannot_be_restored(tmp_path):
    analysis = fit_project(tmp_path) / 'analysis'
    command, env = release_case_invocation(
        tmp_path, 'undo_fit_tables', 'UndoFitTables', 'test_undo_with_unwritable_tables'
    )
    mode = stat.S_IMODE(analysis.stat().st_mode)
    output = tmp_path / 'app.log'
    with (
        output.open('w') as log,
        subprocess.Popen(command, env=env, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT) as app,
    ):
        ready = tmp_path / 'tables-ready'
        try:
            deadline = time.monotonic() + 55
            while not ready.exists() and app.poll() is None and time.monotonic() < deadline:
                time.sleep(0.01)
            assert ready.exists() and app.poll() is None, (
                'Both real fits finish before denying the write:\n' + output.read_text()
            )
            analysis.chmod(mode & ~0o222)
            with pytest.raises(PermissionError), (analysis / 'probe-write').open('xb'):
                pass
            (tmp_path / 'folder-blocked').touch()
            assert app.wait(timeout=25) == 0, output.read_text()
        finally:
            analysis.chmod(mode)
            if app.poll() is None:
                app.kill()
                app.wait(timeout=10)
    case = 'PASS   : edi_app::UndoFitTables::test_undo_with_unwritable_tables('
    assert case in output.read_text(), 'The app performed Undo under the proven write refusal'


def test_edi_undo_removes_the_tables_of_its_undone_fit(tmp_path):
    root = fit_project(tmp_path)
    env = {**os.environ, 'OMP_NUM_THREADS': '1', 'OPENBLAS_NUM_THREADS': '1'}

    def cli(action):
        run = subprocess.run(
            [sys.executable, '-m', 'edi', action, str(root), '--report', 'machine'],
            cwd=ROOT,
            env=env,
            capture_output=True,
            text=True,
            timeout=60,
            check=False,
        )
        assert run.returncode == 0, f'edi {action} completes: {run.stdout}\n{run.stderr}'

    cli('fit')
    analysis = root / 'analysis'
    saved = analysis / 'analysis.edi'
    assert '_fit_result.' in saved.read_text(), 'The real command saved a fitted model'
    for name in REPORTS:
        assert len((analysis / name).read_bytes().splitlines()) > 1, (
            f'The ordinary CLI fit wrote a real result in {name}'
        )
    cli('undo')
    assert '_fit_result.' not in saved.read_text(), 'edi undo really removes the saved fit state'
    assert all(not (analysis / name).exists() for name in REPORTS), (
        'edi undo also removes both outputs of the fit it undid'
    )
