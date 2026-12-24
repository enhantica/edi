# SPDX-License-Identifier: BSD-3-Clause
"""``--output sub/../result`` writes ``result`` and leaves no folder ``sub``, as native ``edi``."""

import runpy
from pathlib import Path

import edi
import pytest
from edi import __main__ as cli

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = ROOT / 'tests/fixtures/fit_quality/joint_fit_record_repro.py'


@pytest.fixture
def project(tmp_path, monkeypatch):
    root = tmp_path / 'one'
    root.mkdir()
    runpy.run_path(str(FIXTURE))['_write_project'](root, {'east': (8, 8, 12, 12)})
    (root / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type single\n', encoding='utf-8'
    )
    monkeypatch.chdir(tmp_path)
    return root


def _names(folder):
    return sorted(path.name for path in folder.iterdir())


@pytest.mark.parametrize(
    ('output', 'made'),
    [
        ('sub/../result', ['one', 'result']),
        ('sub/deeper/../../result/', ['one', 'result']),
        ('new/sub/../result', ['new', 'one']),
        ('result', ['one', 'result']),
    ],
)
def test_only_the_named_folder_is_made(tmp_path, project, output, made):
    assert cli.main(['calc', str(project), '--output', output]) == 0, (
        'the command writes its result'
    )
    assert _names(tmp_path) == made, 'only the folder the output names is made'
    if made[0] == 'new':
        assert _names(tmp_path / 'new') == ['result'], 'only the result is made in the new folder'
    assert next(tmp_path.rglob('result/project.edi')).is_file(), 'the result is a project'


@pytest.mark.parametrize('command', ['fit', 'calc'])
@pytest.mark.parametrize('output', ['sub/..', 'sub/../one', 'sub/../one/result', 'sub/../taken'])
def test_a_refused_output_makes_no_folder(tmp_path, project, command, output, capsys):
    (tmp_path / 'taken').mkdir()
    assert cli.main([command, str(project), '--output', output]) != 0, (
        'the command refuses the output'
    )
    assert f'--output {output}' in capsys.readouterr().err, (
        'the error names the output as it was typed'
    )
    assert _names(tmp_path) == ['one', 'taken'], 'a refused output leaves nothing behind'


@pytest.mark.parametrize('name', ['copy', 'copy.zip'])
def test_a_new_project_is_the_only_thing_made(tmp_path, project, name):
    # The way `magnetic add --output` saves.
    cli._save_as_new(edi.Project.load(project), Path('sub/..') / name, str(project))
    assert _names(tmp_path) == sorted(['one', name]), 'only the new project is made'


def test_two_dots_after_a_link_are_taken_from_the_text(tmp_path, project):
    # A shell's `cd link/..` and the native command read the path this way too.
    (tmp_path / 'far/away').mkdir(parents=True)
    try:
        (tmp_path / 'link').symlink_to('far/away', target_is_directory=True)
    except OSError:
        pytest.skip('no links here')
    assert cli.main(['calc', str(project), '--output', 'link/../result']) == 0, (
        'the command writes its result'
    )
    assert _names(tmp_path) == ['far', 'link', 'one', 'result'], (
        'the result lies beside the link, not beside the folder it leads to'
    )
