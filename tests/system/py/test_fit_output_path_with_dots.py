# SPDX-License-Identifier: BSD-3-Clause
"""``edi fit --output sub/../result`` writes ``result`` and leaves no folder ``sub``."""

import pytest
from edi import __main__ as cli

from tests.conftest import corpus_case_dir


@pytest.fixture
def project(tmp_path, monkeypatch):
    # A small background-only fit. With --output the project itself is only read.
    monkeypatch.chdir(tmp_path)
    return corpus_case_dir('background-lab6') / 'project'


def _names(folder):
    return sorted(path.name for path in folder.iterdir())


@pytest.mark.parametrize(
    ('output', 'made'),
    [
        ('sub/../result', ['result']),
        ('sub/deeper/../../result/', ['result']),
        ('new/sub/../result', ['new']),
        ('result', ['result']),
    ],
)
def test_only_the_named_folder_is_made(tmp_path, project, output, made):
    assert cli.main(['fit', str(project), '--output', output]) == 0, 'the fit writes its result'
    assert _names(tmp_path) == made, 'only the folder the output names is made'
    if made[0] == 'new':
        assert _names(tmp_path / 'new') == ['result'], 'only the result is made in the new folder'
    assert next(tmp_path.rglob('result/project.edi')).is_file(), 'the result is a project'
