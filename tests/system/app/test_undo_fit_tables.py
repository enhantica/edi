"""Undo follows the fit in memory and its two reports on disk."""

import os
import select
import shutil
import stat
import subprocess
import time

import pytest

from tests.fixtures.project_output.command_publication import command_fault  # noqa: F401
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


def await_marker(tmp_path, name, app, output, timeout=55):
    marker = tmp_path / name
    deadline = time.monotonic() + timeout
    while not marker.exists() and app.poll() is None and time.monotonic() < deadline:
        time.sleep(0.01)
    assert marker.exists(), f'The real app reaches {name}:\n{output.read_text()}'
    assert app.poll() is None, f'The app is alive at {name}:\n{output.read_text()}'


@pytest.mark.skipif(
    os.name == 'nt' or os.geteuid() == 0,
    reason='The fixture needs enforced POSIX write permissions',
)
@pytest.mark.parametrize(
    'case',
    [
        'undo_with_unwritable_tables:folder',
        'undo_with_unwritable_tables:packed',
        'failed_write_does_not_give_redo_the_earlier_tables',
    ],
)
def test_history_and_save_as_after_a_table_write_refusal(tmp_path, case):
    analysis = fit_project(tmp_path) / 'analysis'
    command, env = release_case_invocation(
        tmp_path, 'undo_fit_tables', 'UndoFitTables', f'test_{case}'
    )
    mode = stat.S_IMODE(analysis.stat().st_mode)
    output = tmp_path / 'app.log'
    with (
        output.open('w') as log,
        subprocess.Popen(command, env=env, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT) as app,
    ):
        try:
            await_marker(tmp_path, 'tables-ready', app, output)
            analysis.chmod(mode & ~0o222)
            with pytest.raises(PermissionError), (analysis / 'probe-write').open('xb'):
                pass
            (tmp_path / 'folder-blocked').touch()
            if case.startswith('failed_write'):
                await_marker(tmp_path, 'write-failed', app, output)
                analysis.chmod(mode)
                with (analysis / 'probe-write').open('xb'):
                    pass
                (analysis / 'probe-write').unlink()
                (tmp_path / 'folder-writable').touch()
            assert app.wait(timeout=40) == 0, output.read_text()
        finally:
            analysis.chmod(mode)
            if app.poll() is None:
                app.kill()
                app.wait(timeout=10)
    name, _, tag = case.partition(':')
    witness = f'UndoFitTables::test_{name}({tag})'
    assert any(
        line.startswith('PASS') and witness in line for line in output.read_text().splitlines()
    ), 'The app performed the requested history case under the proven write refusal'


def test_history_preserves_user_edited_fit_tables(tmp_path):
    fit_project(tmp_path)
    run_release_case(
        tmp_path,
        'undo_fit_tables',
        'UndoFitTables',
        'test_undo_and_redo_preserve_a_pair_edited_outside_edi',
    )


def test_close_after_undo_while_the_actual_fit_writer_is_active(tmp_path, command_fault):  # noqa: F811
    analysis = fit_project(tmp_path) / 'analysis'
    run_release_case(
        tmp_path, 'undo_fit_tables', 'UndoFitTables', 'test_prepare_saved_fit_for_writer_overlap'
    )
    saved = {
        (analysis / name): (analysis / name).read_bytes() for name in (*REPORTS, 'analysis.edi')
    }
    command, env = release_case_invocation(
        tmp_path, 'undo_fit_tables', 'UndoFitTables', 'test_undo_and_close_with_active_writer'
    )
    ready_fd, writer_ready_fd = os.pipe()
    writer_resume_fd, resume_fd = os.pipe()
    output = tmp_path / 'active-writer.log'
    try:
        with (
            output.open('w') as log,
            subprocess.Popen(
                command,
                env={
                    **env,
                    **command_fault,
                    'EDI_COMMAND_PUBLICATION_PAUSE_AT': str((analysis / 'results.csv').resolve()),
                    'EDI_COMMAND_PUBLICATION_READY_FD': str(writer_ready_fd),
                    'EDI_COMMAND_PUBLICATION_RESUME_FD': str(writer_resume_fd),
                },
                cwd=ROOT,
                stdout=log,
                stderr=subprocess.STDOUT,
                pass_fds=(writer_ready_fd, writer_resume_fd),
            ) as app,
        ):
            try:
                readable, _, _ = select.select([ready_fd], [], [], 40)
                assert readable, 'The running writer must reach its on-disk publication'
                assert os.read(ready_fd, 1) == b'w', (
                    'The actual worker reached its on-disk publication before Undo:\n'
                    + output.read_text()
                )
                assert app.poll() is None, 'The app remains alive while the writer is parked'
                (tmp_path / 'writer-parked').touch()
                await_marker(tmp_path, 'close-requested', app, output, timeout=10)
                os.write(resume_fd, b'w')
                assert app.wait(timeout=20) == 0, output.read_text()
            finally:
                if app.poll() is None:
                    app.kill()
                    app.wait(timeout=10)
    finally:
        for descriptor in (ready_fd, writer_ready_fd, writer_resume_fd, resume_fd):
            os.close(descriptor)
    witness = 'UndoFitTables::test_undo_and_close_with_active_writer()'
    assert any(
        line.startswith('PASS') and witness in line for line in output.read_text().splitlines()
    ), output.read_text()
    assert {file: file.read_bytes() for file in saved if file.is_file()} == saved, (
        'Closing without Save leaves the exact saved A model and tables after the writer exits'
    )
