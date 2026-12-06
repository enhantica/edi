# SPDX-License-Identifier: BSD-3-Clause
"""An operator edit preserves declared parent metadata."""

import easydiffraction as edi

GREY_P1_WITH_DECLARED_PARENT = """data_phase
_edi.schema_version 3
_cell.length_a 4
_cell.length_b 4
_cell.length_c 4
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group_magn.number_BNS 1.2
_parent_space_group.name_H-M_alt 'P -1'
_parent_space_group.IT_number 2
_parent_space_group.reference_setting standard
loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
2 x,y,z,-1
loop_
_space_group_symop_magn_centering.id
_space_group_symop_magn_centering.xyz
1 x,y,z,+1
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Ni1 Ni 0.1 0.2 0.3 1 0.4 Biso
"""


def test_edited_operators_keep_the_explicit_parent():
    """Removing time reversal changes the magnetic group, leaving the given parent intact."""
    structure = edi.StructureFactory.from_cif_str(GREY_P1_WITH_DECLARED_PARENT)
    parent = structure.parent_space_group
    assert parent['name_h_m_alt'] == 'P -1'
    assert parent['it_number'] == '2'
    assert parent['reference_setting'] == 'standard'
    assert structure.space_group_magn['number_bns'] == '1.2'
    structure.set_magnetic_symmetry(['x,y,z,+1'], ['x,y,z,+1'])
    assert structure.parent_space_group == parent
    assert structure.space_group_magn['number_bns'] != '1.2'
