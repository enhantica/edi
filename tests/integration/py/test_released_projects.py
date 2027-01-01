"""Projects that released versions saved still open, with the release's own numbers.

Each folder of `tests/fixtures/released_projects` is the output of one published wheel, and its
`expected.json` names the version, the command and what that version itself read and calculated.
"""

import json
import shutil
from pathlib import Path

import edi
import gemmi
import pytest

from tests.fixtures.released_projects.generate import NAME, NUMBER, PARENTS, facts

RELEASES = Path(__file__).resolve().parents[2] / 'fixtures/released_projects'
EXPECTED = {
    path.parent.name: json.loads(path.read_text()) for path in RELEASES.glob('*/expected.json')
}
# A B tied to a U: the app opens it, Python and the command line do not (ADR-0024 point 10).
REFUSED = [('26.21', 'mixed_displacements')]
PROJECTS = [
    (version, name)
    for version in sorted(EXPECTED)
    for name in EXPECTED[version]['projects']
    if (version, name) not in REFUSED
]
MARKS = {"'?'", '"?"', "'.'", '"."'}


def copied(version, name, folder):
    return Path(shutil.copytree(RELEASES / version / name, folder / 'released'))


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


@pytest.mark.parametrize(('version', 'name'), REFUSED)
def test_python_refuses_a_b_tied_to_a_u_by_the_constraint_s_name(version, name, tmp_path):
    released = copied(version, name, tmp_path)
    assert EXPECTED[version]['projects'][name]['structures'] == ['phase'], (
        'The release itself opened the project it saved'
    )
    with pytest.raises(ValueError, match=r"constraint 'tie' mixes .*Uiso.*Biso"):
        edi.Project.load(str(released))
