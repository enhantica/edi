# SPDX-License-Identifier: BSD-3-Clause
"""`edi fit` on a one-file project does not write over another program's change to that file.

The fit saves into the folder the file was unpacked into and then writes the file again. The
first save must not make the command forget what the file held when it was opened: a change made
to the file while the fit ran stops the second one, and the fitted project is kept beside it.
"""

import shutil
from pathlib import Path

import pytest
from edi import __main__ as cli

_SOURCE = Path(__file__).resolve().parents[3] / 'docs/user/cli/pd-neut-cwl_lbco-hrpt_h5/project.h5'


@pytest.fixture
def archive(tmp_path):
    return Path(shutil.copy(_SOURCE, tmp_path / 'lbco.h5'))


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


def test_a_file_nobody_else_changed_takes_one_fit_after_another(archive, capsys):
    before = archive.read_bytes()

    code = cli.main(['fit', str(archive), '--verbosity', 'off'])
    assert code == 0, 'A file nobody changed takes the fit: ' + capsys.readouterr().err
    assert archive.read_bytes() != before, 'The first fit is written into the file'
    # The file the command wrote is its own: the next run finds nothing to ask about.
    code = cli.main(['fit', str(archive), '--verbosity', 'off'])
    assert code == 0, 'The file as the command left it takes a second fit: ' + (
        capsys.readouterr().err
    )
    assert not archive.with_name('lbco-fitted').exists(), 'No second copy is written'
