# SPDX-License-Identifier: BSD-3-Clause
"""On a terminal a scan's progress row ends once, before anything else is printed."""

import io
import os
import shutil
import subprocess
from importlib.util import find_spec
from pathlib import Path

import edi
import pytest
from edi import __main__ as command

SCAN = Path(__file__).parents[1] / 'tests/fixtures/projects/pd-neut-cwl_cosio-d20_scan-3f/project'


class _Terminal(io.StringIO):
    isatty = staticmethod(lambda: True)


@pytest.fixture
def scan(tmp_path):
    folder = tmp_path / 'scan'
    shutil.copytree(SCAN, folder, ignore=shutil.ignore_patterns('results.csv', 'patterns'))
    return folder


def _after_the_row(text):
    """The lines after the progress row, which is drawn in place and ended once."""
    lines = text.split('\n')
    rows = [index for index, line in enumerate(lines) if '/3 ' in line]
    assert len(rows) == 1, text
    assert 'Saving' not in lines[rows[0]]
    assert lines[rows[0] + 1 :], 'the row was left open'
    return lines[rows[0] + 1 :]


def test_a_saved_fit(scan, monkeypatch):
    monkeypatch.setattr('sys.stdout', terminal := _Terminal())
    assert command.main(['fit', str(scan), '--report', 'human']) == 0
    assert _after_the_row(terminal.getvalue())[0] == f"Saving project to '{scan}'"


def test_a_refused_save(scan, monkeypatch):
    monkeypatch.setattr('sys.stdout', terminal := _Terminal())

    def refused(*_):
        raise edi.IoError('the disk is full')

    monkeypatch.setattr(edi.Project, '_save_fitted', refused)
    assert command.main(['fit', str(scan), '--report', 'human']) != 0
    assert _after_the_row(terminal.getvalue())[0].startswith('schema=')  # the error's record


def test_a_fit_that_fails_after_a_file(scan, monkeypatch):
    monkeypatch.setattr('sys.stdout', terminal := _Terminal())
    fit = command._fit

    def failing(project, **options):
        fit(project, **{**options, 'keep': None})
        raise edi.IoError('the disk is full')

    monkeypatch.setattr(command, '_fit', failing)
    assert command.main(['fit', str(scan), '--report', 'human']) != 0
    assert _after_the_row(terminal.getvalue())[0].startswith('schema=')  # the error's record


def test_a_refused_save_of_the_native_command(scan):
    pty = pytest.importorskip('pty', reason='a terminal is needed')
    cli = Path(find_spec('edi._edi').origin).resolve().parents[2] / 'cli/easydiffraction'
    (scan / 'structures').chmod(0o555)
    shown, terminal = pty.openpty()
    text = b''
    with subprocess.Popen([cli, 'fit', scan], stdout=terminal, stderr=terminal) as process:
        os.close(terminal)
        try:
            while piece := os.read(shown, 65536):
                text += piece
        except OSError:  # how Linux tells that the command has left its terminal
            pass
    os.close(shown)
    (scan / 'structures').chmod(0o755)
    assert process.returncode == 1
    after = _after_the_row(text.decode().replace('\r\n', '\n'))
    assert after[0].startswith('edi fit: cannot save the project')


def test_a_stopped_fit(scan, monkeypatch):
    monkeypatch.setattr('sys.stdout', terminal := _Terminal())
    project = edi.Project.load(str(scan))
    command.human_fit(
        project,
        edi.VerbosityEnum.COMPACT,
        'scan',
        cancel=lambda: '1/3 ' in terminal.getvalue(),
    )
    assert _after_the_row(terminal.getvalue()) == ['']
