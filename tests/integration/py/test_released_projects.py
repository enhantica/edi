"""Projects that released versions saved still open, with the release's own numbers.

Each folder of `tests/fixtures/released_projects` is the output of one published wheel, and its
`expected.json` names the version, the command and what that version itself read and calculated.
"""

import json
import shutil
import subprocess
import sys
from pathlib import Path

import edi
import gemmi
import pytest

from tests.fixtures.released_projects.generate import NAME, NUMBER, PARENTS, facts, project_files

RELEASES = Path(__file__).resolve().parents[2] / 'fixtures/released_projects'
EXPECTED = {
    path.parent.name: json.loads(path.read_text()) for path in RELEASES.glob('*/expected.json')
}
# A B tied to a U opens, but nothing is calculated, fitted or saved before its repair (ADR-0024).
UNREPAIRED = [('26.21', 'mixed_displacements')]
PROJECTS = [
    (version, name)
    for version in sorted(EXPECTED)
    for name in EXPECTED[version]['projects']
    if (version, name) not in UNREPAIRED
]
MARKS = {"'?'", '"?"', "'.'", '"."'}


def copied(version, name, folder):
    return Path(shutil.copytree(RELEASES / version / name, folder / name))


def same_facts(project, version, name):
    expected = EXPECTED[version]['projects'][name]
    found = facts(project)
    assert found['structures'] == expected['structures'], (
        f'The project of {version} opens with every structure it was saved with'
    )
    assert found['datasets'].keys() == expected['datasets'].keys(), (
        f'The project of {version} opens with every dataset it was saved with'
    )
    for dataset, numbers in expected['datasets'].items():
        assert found['datasets'][dataset]['points'] == numbers['points'], (
            f'{dataset} keeps the points that {version} compared with its calculation'
        )
        assert found['datasets'][dataset]['chi_square'] == pytest.approx(
            numbers['chi_square'], rel=1e-6
        ), f'{dataset} has the chi-square that {version} itself calculated'


def parent_tokens(folder):
    """Return the two parent items of each structure as gemmi finds them."""
    return {
        path.stem: [
            token
            for item in (NAME, NUMBER)
            for token in gemmi.cif.read_file(str(path)).sole_block().find_values(item)
        ]
        for path in sorted((folder / 'structures').glob('*.edi'))
    }


def test_every_listed_release_has_its_projects():
    assert set(EXPECTED) == {'26.17', '26.18.2', '26.20', '26.21'}, (
        'A release keeps its projects here once it has them'
    )
    for version, record in EXPECTED.items():
        assert record['version'] == version and version in record['command'], (
            'Every set of projects names the version and the command that wrote it'
        )


@pytest.mark.parametrize(('version', 'name'), PROJECTS)
def test_project_of_a_release_opens_and_calculates_the_same(version, name, tmp_path):
    released = copied(version, name, tmp_path)
    same_facts(edi.Project.load(str(released)), version, name)


@pytest.mark.parametrize(('version', 'name'), PROJECTS)
def test_project_of_a_release_is_the_same_after_a_save(version, name, tmp_path):
    saved = tmp_path / 'saved'
    edi.Project.load(str(copied(version, name, tmp_path))).save_as(str(saved))
    same_facts(edi.Project.load(str(saved)), version, name)


@pytest.mark.parametrize('version', sorted(EXPECTED))
def test_save_leaves_out_a_quoted_mark_of_the_parent(version, tmp_path):
    released = copied(version, 'parent_marks', tmp_path)
    before = parent_tokens(released)
    assert {name.split('_', 1)[1] for name in before} == set(PARENTS), (
        'The release saved a structure for each way to give a mark'
    )
    assert all(MARKS & set(tokens) for tokens in before.values()), (
        'Every structure of the release holds a mark in quotes'
    )
    project = edi.Project.load(str(released))
    for structure in project.structures:
        parent = structure.parent_space_group
        assert not {'?', '.'} & {parent['name_h_m_alt'], parent['it_number']}, (
            f'{structure.name} reads a quoted mark of its parent as not given'
        )
    saved = tmp_path / 'saved'
    project.save_as(str(saved))
    assert parent_tokens(saved) == {
        name: [token for token in tokens if token not in MARKS] for name, tokens in before.items()
    }, 'The next save leaves the marks out and keeps what the file really gives'


def displacements(folder):
    """Return the kind and value of each atom's displacement as gemmi finds them."""
    block = gemmi.cif.read_file(str(folder / 'structures/phase.edi')).sole_block()
    table = block.find('_atom_site.', ['id', 'adp_type', 'adp_iso'])
    return {row[0]: (row[1], float(row[2].partition('(')[0])) for row in table}


def files(folder):
    return {path: path.read_bytes() for path in folder.rglob('*') if path.is_file()}


def parameters(project):
    """Return the name, value, uncertainty and free box of every parameter, in their order."""
    return [
        (item.name, item.value, item.uncertainty, item.free and not item.user_constrained)
        for item in project.parameters
    ]


def untied(released, folder):
    """Return the parameters of the same files without their constraint, which ties nothing."""
    copy = Path(shutil.copytree(released, folder / 'untied'))
    analysis = copy / 'analysis/analysis.edi'
    text = analysis.read_text()
    tie = 'loop_\n_constraint.id\n_constraint.expression\ntie "b = a"\n'
    assert text.count(tie) == 1, 'The release saved the one constraint'
    analysis.write_text(text.replace(tie, ''))
    return parameters(edi.Project.load(str(copy)))


def fitted_numbers(folder):
    """Return each fitted value with its uncertainty from the release's own table of results."""
    text = (folder / 'analysis/analysis.edi').read_text()  # it has no block name of its own
    block = gemmi.cif.read_string('data_analysis\n' + text).sole_block()
    return sorted(
        tuple(map(float, row))
        for row in block.find('_fit_result_parameter.', ['value', 'uncertainty'])
    )


def with_another_b(folder):
    """Write the same project with a number of its own for B."""
    released = folder / 'another_number'
    for path, content in project_files(released.name).items():
        (released / path).parent.mkdir(parents=True, exist_ok=True)
        (released / path).write_bytes(content)
    return released


@pytest.mark.parametrize('other', [False, True], ids=['as-saved', 'another-number'])
@pytest.mark.parametrize(('version', 'name'), UNREPAIRED)
def test_project_with_a_b_tied_to_a_u_opens_and_waits_for_its_repair(
    version, name, other, tmp_path
):
    released = with_another_b(tmp_path) if other else copied(version, name, tmp_path)
    before = files(released)
    given = displacements(released)
    assert given == {'A': ('Biso', 1.54), 'B': ('Uiso', 0.77 if other else 1.54)}, (
        'The files hold a B and a U that their constraint ties'
    )
    with pytest.warns(UserWarning, match="constraint 'tie' mixes"):
        project = edi.Project.load(str(released))
    opened = parameters(project)

    def boxes_but_b(rows):
        # The box of B belongs to its tie, so it is not asked of the files without one.
        b = [index for index, row in enumerate(rows) if row[0] == 'adp_iso'][1]
        return [row[:3] if index == b else row for index, row in enumerate(rows)]

    assert boxes_but_b(opened) == boxes_but_b(untied(released, tmp_path)), (
        'The project opens with every value, uncertainty and free box its files hold'
    )
    free = sorted(row[1:3] for row in boxes_but_b(opened) if row[3:] == (True,))
    assert free == fitted_numbers(released), (
        'The free parameters are those the release fitted, with its values and uncertainties'
    )
    saved = tmp_path / 'saved'
    for what, act in (
        ('calculate', project.analysis.calculate),
        ('fit', project.analysis.fit),
        ('save in place', project.save),
        ('save as', lambda: project.save_as(str(saved))),
        ('undo', project._undo_fit),
    ):
        with pytest.raises(ValueError, match="constraint 'tie' mixes"):
            act()
        assert parameters(project) == opened, f'The refusal to {what} changes no parameter'
        assert files(released) == before, f'The refusal to {what} leaves every byte of the project'
    assert not saved.exists(), 'Nothing is written before the repair'


@pytest.mark.parametrize('repair', ['switch-off', 'same-kind'])
def test_project_with_a_b_tied_to_a_u_works_again_once_repaired(repair, tmp_path):
    released = with_another_b(tmp_path)
    with pytest.warns(UserWarning, match="constraint 'tie' mixes"):
        project = edi.Project.load(str(released))
    if repair == 'switch-off':
        project.analysis.constraints['tie'].enabled = False
        expected = displacements(released)
    else:
        project.structure.atom_sites['B'].adp_type = 'Biso'
        expected = {'A': ('Biso', 1.54), 'B': ('Biso', 1.54)}  # both a B now, so b = a holds
    saved = tmp_path / 'saved'
    project.analysis.calculate()
    project.save_as(str(saved))
    assert displacements(saved) == expected, 'The repaired project is calculated and saved'


@pytest.mark.parametrize('command', ['fit', 'calc', 'undo'])
@pytest.mark.parametrize(('version', 'name'), UNREPAIRED)
def test_command_on_a_project_with_a_b_tied_to_a_u_leaves_it_as_it_was(
    version, name, command, tmp_path
):
    released = copied(version, name, tmp_path)
    before = files(released)
    run = subprocess.run(
        [sys.executable, '-m', 'edi', command, str(released)],
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )
    assert run.returncode != 0, f'The command {command} refuses the project before its repair'
    assert files(released) == before, f'The command {command} leaves every byte of the project'
    assert run.stderr.count("constraint 'tie' mixes") >= 2, (
        'The command warns as it opens the project, and names the constraint again as it refuses'
    )


# Every command that saves into the project itself, beside fit, calc and undo.
SAVING = {
    'bonds-set': ['bonds', 'set', 'PROJECT', 'phase', 'Fe', 'Fe', '1', '3'],
    'bonds-reset': ['bonds', 'reset', 'PROJECT', 'phase', 'Fe', 'Fe'],
    'bonds-margin': ['bonds', 'margin', 'PROJECT', 'phase', '0.3'],
    'instrument-load': ['instrument', 'load', 'PROJECT', 'bank', 'INSTRUMENT'],
    'magnetic-add': [
        'magnetic',
        'add',
        'PROJECT',
        '--parent',
        'phase',
        '--k',
        '0,0,0',
        '--node',
        '0',
    ],
}


def saving_command(command, project, folder):
    """Run the command on the project, with a healthy project's instrument file."""
    instrument = folder / 'bank.instprm'
    if 'INSTRUMENT' in SAVING[command]:
        healthy = edi.Project.load(str(copied('26.21', 'fitted', folder / 'healthy')))
        healthy.experiments['bank'].save_instrument_file(str(instrument))
    places = {'PROJECT': str(project), 'INSTRUMENT': str(instrument)}
    return subprocess.run(
        [sys.executable, '-m', 'edi', *(places.get(word, word) for word in SAVING[command])],
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )


@pytest.mark.parametrize('command', SAVING)
def test_command_saves_a_healthy_project_in_place(command, tmp_path):
    project = copied('26.21', 'fitted', tmp_path)
    before = files(project)
    run = saving_command(command, project, tmp_path)
    assert run.returncode == 0 and files(project) != before, (
        f'{command} saves into the project it is given: {run.stderr}'
    )


@pytest.mark.parametrize('command', SAVING)
@pytest.mark.parametrize(('version', 'name'), UNREPAIRED)
def test_saving_command_leaves_a_project_with_a_b_tied_to_a_u(version, name, command, tmp_path):
    released = copied(version, name, tmp_path)
    before = files(released)
    run = saving_command(command, released, tmp_path)
    assert run.returncode != 0 and "constraint 'tie' mixes" in run.stderr, (
        f'{command} refuses the project before its repair and names the constraint'
    )
    assert files(released) == before, f'{command} leaves every byte of the project'
