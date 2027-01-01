# SPDX-FileCopyrightText: 2026 EasyDiffraction contributors <https://github.com/easyscience/edi>
# SPDX-License-Identifier: BSD-3-Clause
"""A saved project whose constraint ties a B to a U opens in Python and the command line.

Versions before 27.1 saved such a project, so it opens with its values and a warning that names the
constraint. Nothing is calculated, fitted or saved until the constraint is changed, switched off or
removed, and no value is converted (edi ADR-0024 point 10).
"""

import hashlib
import shutil
import subprocess
from importlib.util import find_spec
from pathlib import Path

import edi
import pytest
from edi.__main__ import main

EXAMPLE = (
    Path(__file__).resolve().parents[1] / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
)
CODE = 'crysta.domain.constraint_displacement'
NAMED = "constraint 'biso_Ba' mixes"


def files(folder):
    return {
        str(path.relative_to(folder)): hashlib.sha256(path.read_bytes()).hexdigest()
        for path in sorted(folder.rglob('*'))
        if path.is_file()
    }


@pytest.fixture
def saved(tmp_path):
    """The example, which ties Ba's B to La's, with Ba's value read as a U of 0.006."""
    folder = tmp_path / 'project'
    shutil.copytree(EXAMPLE, folder)
    structure = folder / 'structures/lbco.edi'
    text = structure.read_text(encoding='utf-8')
    b_row = 'Ba Ba 0 0 0 a 0.5 0.5 Biso'
    assert text.count(b_row) == 1
    structure.write_text(text.replace(b_row, 'Ba Ba 0 0 0 a 0.5 0.006 Uiso'), encoding='utf-8')
    return folder


@pytest.fixture
def opened(saved):
    with pytest.warns(UserWarning, match=CODE) as told:
        project = edi.Project.load(saved)
    [message] = [str(warning.message) for warning in told if CODE in str(warning.message)]
    assert NAMED in message
    assert 'changed, switched off or removed' in message
    return project


def ba(project):
    return project.structures['lbco'].atom_sites['Ba']


def assert_held(action):
    with pytest.raises((edi.ValidationError, ValueError), match=NAMED):
        action()


def test_it_opens_with_its_values_as_saved(opened):
    assert ba(opened).adp_type == 'Uiso'
    assert ba(opened).adp_iso.value == pytest.approx(0.006)
    assert opened.structures['lbco'].atom_sites['La'].adp_iso.value == pytest.approx(0.5)
    assert opened.analysis.constraints['biso_Ba'].enabled


@pytest.mark.parametrize('action', ['calculate', 'fit', 'save', 'save_as'])
def test_it_refuses_by_the_constraints_name(opened, saved, tmp_path, action):
    before = files(saved)
    target = tmp_path / 'copy'
    actions = {
        'calculate': opened.analysis.calculate,
        'fit': opened.analysis.fit,
        'save': opened.save,
        'save_as': lambda: opened.save_as(str(target)),
    }
    assert_held(actions[action])
    assert files(saved) == before
    assert not target.exists()
    assert ba(opened).adp_iso.value == pytest.approx(0.006)


def states(project):
    return [(one.value, one.uncertainty, one.free) for one in project.parameters]


@pytest.fixture
def saved_fit(saved):
    """The same project with the start values that a saved fit keeps."""
    analysis = saved / 'analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    start = (
        'loop_\n_fit_parameter.id\n_fit_parameter.start_value\n_fit_parameter.start_uncertainty\n'
        'structure.La.adp_iso 0.4 .\n'
    )
    analysis.write_text(f'{text.rstrip()}\n\n{start}', encoding='utf-8')
    return saved


def test_undo_of_the_saved_fit_refuses_and_changes_nothing(saved_fit):
    before = files(saved_fit)
    with pytest.warns(UserWarning, match=NAMED):
        project = edi.Project.load(saved_fit)
    shown = states(project)
    assert_held(project._undo_fit)
    assert states(project) == shown
    project.analysis.constraints.remove('biso_Ba')
    restored, nothing = project._undo_fit()
    assert not nothing
    assert restored
    assert project.structures['lbco'].atom_sites['La'].adp_iso.value == pytest.approx(0.4)
    assert files(saved_fit) == before


REPORT = 'reports/pd-neut-cwl_lbco-hrpt.html'


@pytest.fixture
def reported(saved):
    """The same project with an earlier report, which has its calculated pattern."""
    report = saved / REPORT
    report.parent.mkdir(exist_ok=True)
    report.write_text('<p>the earlier report</p>', encoding='utf-8')
    return saved


@pytest.mark.parametrize('action', ['save', 'save_html', 'save_html inside', 'save_cif'])
def test_no_report_is_written_over_the_saved_one(reported, action):
    before = files(reported)
    with pytest.warns(UserWarning, match=NAMED):
        project = edi.Project.load(reported)
    actions = {
        'save': project.report.save,
        'save_html': project.report.save_html,
        'save_html inside': lambda: project.report.save_html(reported / REPORT),
        'save_cif': project.report.save_cif,
    }
    assert_held(actions[action])
    assert files(reported) == before
    project.analysis.constraints.remove('biso_Ba')
    actions[action]()
    assert files(reported) != before


def test_no_report_is_written_through_a_linked_folder(reported, tmp_path):
    outside = tmp_path / 'outside'
    (reported / 'reports').rename(outside)
    try:
        (reported / 'reports').symlink_to(outside, target_is_directory=True)
    except OSError:
        pytest.skip('this account may not make links')
    before = files(outside)
    with pytest.warns(UserWarning, match=NAMED):
        project = edi.Project.load(reported)
    assert_held(project.report.save_html)
    assert_held(lambda: project.report.save_html(reported / REPORT))
    assert files(outside) == before


def test_another_letter_case_of_the_folder_is_the_same_folder(reported):
    spelled = reported.parent / reported.name.upper()
    if not spelled.exists():
        pytest.skip('this file system tells letter cases apart')
    before = files(reported)
    with pytest.warns(UserWarning, match=NAMED):
        project = edi.Project.load(reported)
    assert_held(lambda: project.report.save_html(spelled / REPORT))
    assert files(reported) == before


@pytest.mark.parametrize('action', ['save', 'save_html', 'save_cif'])
def test_a_refused_report_leaves_the_pattern_shown(tmp_path, action):
    folder = tmp_path / 'project'
    shutil.copytree(EXAMPLE, folder)
    project = edi.Project.load(folder)
    project.analysis.calculate()
    ba(project).adp_type = 'Uiso'
    shown = list(project.experiments['hrpt'].data.intensity_calc)
    assert any(shown)
    assert_held(getattr(project.report, action))
    assert list(project.experiments['hrpt'].data.intensity_calc) == shown


def test_a_report_beside_the_project_is_still_written(reported, tmp_path, capfd):
    before = files(reported)
    beside = tmp_path / 'beside.html'
    assert main(['report', str(reported), '--output', str(beside)]) == 0
    assert NAMED in capfd.readouterr().err
    assert beside.is_file()
    assert files(reported) == before


def test_the_report_command_refuses_and_changes_nothing(reported, capfd):
    before = files(reported)
    assert main(['report', str(reported)]) == 1
    told = capfd.readouterr()
    assert sum(NAMED in line for line in told.err.splitlines()) == 2
    assert 'Wrote' not in told.out
    assert files(reported) == before


def remove(project):
    project.analysis.constraints.remove('biso_Ba')


def switch_off(project):
    project.analysis.constraints['biso_Ba'].enabled = False


def change(project):
    project.analysis.constraints['biso_Ba'].expression = 'biso_Ba = 0.007'


def same_kind(project):
    ba(project).adp_type = 'Biso'


@pytest.mark.parametrize(
    ('repair', 'value'),
    [(remove, 0.006), (switch_off, 0.006), (change, 0.007), (same_kind, 0.5)],
    ids=['removed', 'switched off', 'changed', 'one kind'],
)
def test_a_repair_frees_it(opened, saved, recwarn, repair, value):
    repair(opened)
    opened.analysis.calculate()
    assert ba(opened).adp_iso.value == pytest.approx(value)
    opened.save()
    recwarn.clear()
    again = edi.Project.load(saved)
    assert not [warning for warning in recwarn if CODE in str(warning.message)]
    assert ba(again).adp_iso.value == pytest.approx(value)


def test_two_such_constraints_are_put_right_one_after_another(saved):
    structure = saved / 'structures/lbco.edi'
    text = structure.read_text(encoding='utf-8')
    structure.write_text(
        text.replace('O O 0 0.5 0.5 c 1 0.5() Biso', 'O O 0 0.5 0.5 c 1 0.006 Uiso'),
        encoding='utf-8',
    )
    analysis = saved / 'analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    alias = 'biso_Ba lbco.atom_site.Ba.adp_iso\n'
    text = text.replace(alias, alias + 'biso_O lbco.atom_site.O.adp_iso\n').rstrip('\n')
    analysis.write_text(text + '\nbiso_O "biso_O = biso_La"\n', encoding='utf-8')
    with pytest.warns(UserWarning, match='these constraints'):
        project = edi.Project.load(saved)

    constraints = project.analysis.constraints
    constraints.remove('biso_Ba')
    constraints.create(id='good', expression='biso_Ba = 0.007')
    with pytest.raises(edi.ValidationError, match='biso_O'):
        project.analysis.calculate()
    constraints.remove('good')
    with pytest.raises(edi.ValidationError, match="constraint 'bad' mixes") as refused:
        constraints.create(id='bad', expression='biso_Ba = biso_La')
    assert 'biso_O' not in str(refused.value)
    assert 'bad' not in [constraint.id for constraint in constraints]
    constraints.remove('biso_O')
    project.analysis.calculate()


def test_another_fault_still_refuses_the_load(saved):
    analysis = saved / 'analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8').rstrip('\n')
    analysis.write_text(text + '\nlost "biso_La = no_such_alias"\n', encoding='utf-8')
    with pytest.raises(edi.ValidationError, match='no_such_alias'):
        edi.Project.load(saved)


def cli(*arguments):
    extension = find_spec('edi._edi')
    assert extension is not None
    assert extension.origin is not None
    program = Path(extension.origin).resolve().parents[2] / 'cli' / 'easydiffraction'
    return subprocess.run(
        [str(program if program.is_file() else program.with_suffix('.exe')), *map(str, arguments)],
        capture_output=True,
        text=True,
        encoding='utf-8',
        timeout=60,
        check=False,
    )


@pytest.mark.parametrize('command', ['calc', 'fit', 'undo'])
@pytest.mark.parametrize('dry', [False, True], ids=['in place', 'dry'])
def test_the_python_command_line_says_it_at_the_opening(saved_fit, capfd, command, dry):
    before = files(saved_fit)
    assert main([command, str(saved_fit), *(['--dry'] if dry else [])]) == 1
    warning, refusal = [line for line in capfd.readouterr().err.splitlines() if NAMED in line]
    assert warning.startswith(f'edi {command}: {CODE}: {NAMED}')
    assert 'saved' not in refusal
    assert files(saved_fit) == before


@pytest.mark.parametrize('command', ['calc', 'fit'])
def test_nothing_is_left_at_the_output(saved, tmp_path, command):
    before = files(saved)
    assert main([command, str(saved), '--output', str(tmp_path / 'made')]) == 1
    assert files(saved) == before
    assert [path.name for path in tmp_path.iterdir()] == ['project']


@pytest.mark.parametrize('place', ['in place', 'output', 'dry'])
def test_the_command_line_opens_it_and_fits_nothing(saved, tmp_path, place):
    before = files(saved)
    target = tmp_path / 'fitted'
    options = {'in place': [], 'output': ['--output', target], 'dry': ['--dry']}[place]
    run = cli('fit', saved, *options)
    assert run.returncode == 1
    warning, refusal = [line for line in run.stderr.splitlines() if NAMED in line]
    assert 'opens with its values as saved' in warning
    assert CODE in warning
    assert 'saved' not in refusal
    assert files(saved) == before
    assert not target.exists()


@pytest.mark.parametrize(
    ('command', 'arguments', 'status'),
    [
        ('bonds', ['list', '{project}', 'lbco'], 0),
        ('bonds', ['margin', '{project}', 'lbco', '0.3'], 1),
        ('instrument', ['save', '{project}', 'hrpt', '{out}/hrpt.instr'], None),
        ('export', ['FullProf', '{project}', '{out}/fullprof'], 1),
    ],
    ids=['bonds list', 'bonds margin', 'instrument save', 'export'],
)
def test_the_other_commands_say_it_and_change_nothing(saved, tmp_path, command, arguments, status):
    before = files(saved)
    run = cli(command, *(text.format(project=saved, out=tmp_path) for text in arguments))
    assert run.stderr.startswith(f'edi {command}: {CODE}: {NAMED}')
    assert status is None or run.returncode == status
    if status == 1:
        assert sum(NAMED in line for line in run.stderr.splitlines()) == 2
    assert files(saved) == before
