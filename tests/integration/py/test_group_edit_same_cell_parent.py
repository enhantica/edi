"""An operator edit keeps a declared parent only when it holds the new group in the same cell."""

import warnings

import edi
import gemmi
import pytest

from tests.fixtures.project_exports.powder import write_project

PNMA_OPERATIONS = tuple(op.wrap().triplet() for op in gemmi.SpaceGroup('P n m a').operations())
INVERSION = ('x,y,z', '-x,-y,-z')


def child(parent, number):
    """An identity magnetic group whose file records no child transform for its parent."""
    return f"""data_salt
_edi.schema_version 3
_space_group.name_h_m 'P 1'
_parent_space_group.name_H-M_alt '{parent}'
_parent_space_group.IT_number {number}
_cell.length_a 5.42
_cell.length_b 6.12
_cell.length_c 7.18
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
A Co a 0.137 0.271 0.392 1 0.4 Biso
"""


@pytest.mark.parametrize(
    ('declared', 'number', 'operations', 'expected'),
    [
        pytest.param('P 1', 1, INVERSION, 'P -1', id='identity-parent-lacks-inversion'),
        pytest.param('P 1', 1, PNMA_OPERATIONS, 'P n m a', id='identity-parent-lacks-pnma'),
        pytest.param('P n m a', 62, PNMA_OPERATIONS, None, id='pnma-parent-holds-pnma'),
    ],
)
def test_operator_edit_tests_the_parent_in_the_same_cell(
    tmp_path, declared, number, operations, expected
):
    parent_operations = {op.wrap().triplet() for op in gemmi.SpaceGroup(declared).operations()}
    assert set(operations).issubset(parent_operations) is (expected is None), (
        'The independent operation tables decide whether the declared parent holds the new group'
    )
    project = edi.Project.load(
        write_project(tmp_path / 'input', structure=child(declared, number))
    )
    structure = project.structures[0]
    assert structure.parent_space_group['it_number'] == str(number), (
        'Opening the file keeps its declared parent'
    )
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        structure.set_magnetic_symmetry([op + ',+1' for op in operations])
    told = [str(row.message) for row in caught if 'parent' in str(row.message).lower()]
    wanted = gemmi.SpaceGroup(expected or declared)
    if expected is None:
        assert told == [], 'A parent that holds the new operations stays without a message'
    else:
        assert len(told) == 1, 'One message reports the parent that the edit replaced'
        assert declared in told[0], 'The message names the parent that was declared'
        assert expected in told[0], 'The message names the parent that took its place'

    saved = tmp_path / 'saved'
    project.save_as(saved)
    for stage, model in (('edit', project), ('reopen', edi.Project.load(saved))):
        parent = model.structures[0].parent_space_group
        found = gemmi.SpaceGroup(parent['name_h_m_alt'] or int(parent['it_number']))
        assert found.number == wanted.number, (
            f'After {stage} the parent is the group that holds the edited operations'
        )


def test_reading_leaves_a_parent_without_a_child_transform_untested(tmp_path):
    # The file does not say how its cell lies in the parent, so a load cannot contradict it.
    text = child('P 1', 1).replace('1 x,y,z,+1\n', '1 x,y,z,+1\n2 -x,-y,-z,+1\n')
    project = edi.Project.load(write_project(tmp_path / 'input', structure=text))
    project.save_as(tmp_path / 'saved')
    for model in (project, edi.Project.load(tmp_path / 'saved')):
        assert model.structures[0].parent_space_group['it_number'] == '1', (
            'Opening and saving keep the parent the file declares'
        )
