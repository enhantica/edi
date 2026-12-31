# SPDX-License-Identifier: BSD-3-Clause
"""`edi fit` on a one-file project takes the file as the command itself left it.

Two runs, each of which writes the whole file: a system test, for its time.
"""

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
