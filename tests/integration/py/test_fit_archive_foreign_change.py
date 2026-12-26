# SPDX-License-Identifier: BSD-3-Clause
"""`edi fit` on a one-file project does not write over another program's change to that file.

The fit saves into the folder the file was unpacked into and then writes the file again. The
first save must not make the command forget what the file held when it was opened: a change made
to the file while the fit ran stops the second one, and the fitted project is kept beside it.
"""

from pathlib import Path

import edi
import pytest
from edi import __main__ as cli

from tests.conftest import corpus_case_dir


@pytest.fixture
def archive(tmp_path):
    file = tmp_path / 'lbco.h5'
    project = edi.Project.load(corpus_case_dir('lbco-hrpt-s2') / 'project')
    # What is saved matters here and not the fit, so one value is fitted.
    for parameter in project.free_parameters:
        parameter.free = False
    project.experiments[0].linked_structures[0].scale.free = True
    project.save_as(file)
    return file


def _changed_while_fitting(monkeypatch, archive: Path) -> bytes:
    """Another program writes the file once the command has read it; the bytes it left."""
    theirs = archive.read_bytes() + b'\n'  # a save compares the bytes and nothing else
    opened = cli._open

    def open_then_change(args, **options):
        project = opened(args, **options)
        archive.write_bytes(theirs)
        return project

    monkeypatch.setattr(cli, '_open', open_then_change)
    return theirs


def test_a_fit_stops_at_a_file_changed_meanwhile_and_keeps_its_result(
    archive, monkeypatch, capsys
):
    theirs = _changed_while_fitting(monkeypatch, archive)

    code = cli.main(['fit', str(archive), '--verbosity', 'off'])

    said = capsys.readouterr().err
    assert code == 1, 'A fit that cannot save its result says so by its exit code: ' + said
    assert archive.read_bytes() == theirs, "The other program's change stays as it is"
    kept = archive.with_name('lbco-fitted')
    assert 'another program changed lbco.h5' in said, 'The refusal names the changed file'
    assert str(kept) in said, 'The refusal names the place of the fitted project'
    assert (kept / 'project.edi').is_file(), 'The fitted project is kept beside the file'


def test_overwrite_saves_the_fit_over_the_changed_file(archive, monkeypatch, capsys):
    theirs = _changed_while_fitting(monkeypatch, archive)

    code = cli.main(['fit', str(archive), '--verbosity', 'off', '--overwrite'])

    assert code == 0, 'With --overwrite the fit is saved: ' + capsys.readouterr().err
    assert archive.read_bytes() != theirs, 'The file holds the fit that was asked for'
    assert not archive.with_name('lbco-fitted').exists(), 'A saved fit leaves no second copy'
