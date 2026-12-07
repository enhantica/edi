"""CoSiO and WISH parent references and signed inverse amplitudes."""

import json
import math
import shutil
from decimal import Decimal
from pathlib import Path

import gemmi

from tests.fixtures.magnetic_pnma import reference
from tests.fixtures.symmetry_mode_fitting import rotational

PARENT = reference.ROOT / 'nuclear.edi'
RECORD = """data_parent-record-control
_parent_space_group.name_H-M_alt 'Pm-3m'
_parent_space_group.IT_number 221
_parent_space_group.child_transform_Pp_abc 'a,b,c;0,0,0'
_space_group_name_H-M_alt 'P 1'
_cell_length_a 4.1
_cell_length_b 4.0
_cell_length_c 3.9
_cell_angle_alpha 90
_cell_angle_beta 90
_cell_angle_gamma 90
loop_
_atom_site_label
_atom_site_type_symbol
_atom_site_fract_x
_atom_site_fract_y
_atom_site_fract_z
_atom_site_occupancy
_atom_site_U_iso_or_equiv
C1 C 0.02 0.01 0.00 0.95 0.01
O1 O 0.50 0.50 0.51 0.9 0.01
"""

# The canonical Pnma polar directions are -x,+z at the four mirror sites
# and +z,-x,-y at the general site. Entries index the external delta loop.
DISPLACIVE_ROWS = (-1, 2, -3, 4, -5, 6, -7, 8, 11, -9, -10)


def inverse_values(child_text, parent_text):
    child = reference.columns(child_text)
    parent = reference.columns(parent_text)
    ids = child['_atom_site_label']
    parent_ids = parent['_atom_site.id']
    values = {}
    directions = child['_iso_deltacoordinate_label']
    for family, targets in (
        (
            'displacive',
            [
                (*directions[abs(row) - 1].rsplit('_d', 1), -1 if row < 0 else 1)
                for row in DISPLACIVE_ROWS
            ],
        ),
        ('occupancy', [(site, '', 1) for site in ids]),
    ):
        result = []
        for site, axis, sign in targets:
            index = ids.index(site)
            parent_index = parent_ids.index(site.removesuffix('_1'))
            field = f'fract_{axis}' if axis else 'occupancy'
            delta = float(child[f'_atom_site_{field}'][index]) - float(
                parent[f'_atom_site.{field}'][parent_index]
            )
            factor = math.sqrt(int(child['_atom_site_symmetry_multiplicity'][index]))
            if axis:
                delta -= round(delta)
                length = 'abc'['xyz'.index(axis)]
                factor *= float(parent[f'_cell.length_{length}'][0])
            # Both child coordinates and occupancies print five decimals.
            result.append([sign * factor * delta, factor * 5e-6 + 1e-10])
        values[family] = result
    values['strain'] = []
    for axis in 'abc':
        base = float(parent[f'_cell.length_{axis}'][0])
        value = float(child[f'_cell_length_{axis}'][0]) / base - 1
        values['strain'].append([value, 5e-6 / base + 1e-10, base])
    return values


def prepare(root, measured):
    root = Path(root)
    child = root / 'mixed/structures/cosio.edi'
    child.write_text(
        child.read_text() + "\n_parent_space_group.name_H-M_alt 'Pnma'\n"
        '_parent_space_group.IT_number 62\n'
        "_parent_space_group.child_transform_Pp_abc 'a,b,c;0,0,0'\n"
        'loop_\n_parent_propagation_vector.id\n_parent_propagation_vector.kxkykz\n1 0,0,0\n'
    )
    parent = PARENT.read_text().replace('data_cosio', 'data_reference-parent', 1)
    alternate = (
        parent
        .replace('data_reference-parent', 'data_alternate-parent', 1)
        .replace('10.308064', '10.321064', 1)
        .replace('Co2_1 Co c 0.2809', 'Co2_1 Co c 0.2819', 1)
        .replace('O1_1 O c 0.0896 0.25 0.773 1 ', 'O1_1 O c 0.0896 0.25 0.773 0.99 ', 1)
    )
    (child.parent / 'reference-parent.edi').write_text(parent)
    (child.parent / 'alternate-parent.edi').write_text(alternate)
    (root / 'reused-parent.edi').write_text(
        alternate.replace('data_alternate-parent', 'data_reference-parent', 1)
    )
    replacement = root / 'replacement'
    shutil.copytree(root / 'mixed', replacement)
    invalid = replacement / 'structures'
    invalid.joinpath('wrong-group.edi').write_text(
        parent.replace('data_reference-parent', 'data_wrong-group').replace(
            '_space_group.name_h_m "P n m a"\n_space_group.coord_system_code abc',
            '_space_group.name_h_m "P 1"',
        )
    )
    invalid.joinpath('wrong-sites.edi').write_text(
        parent
        .replace('data_reference-parent', 'data_wrong-sites')
        .replace('Co1_1 Co ', 'Co1_1 Ni ')
        .replace('Co2_1 Co ', 'Co2_1 Ni ')
    )
    (root / 'mode-inverse.json').write_text(
        json.dumps({
            'reference-parent': inverse_values(rotational.CHILD, parent),
            'alternate-parent': inverse_values(rotational.CHILD, alternate),
        })
    )
    reference.project(
        root / 'parent-record', RECORD, measured.replace('\ncosio ', '\nparent-record-control ')
    )


def reduced_displacive_capture():
    """Remove one CoSiO column and independently set its displacement to zero."""
    block = gemmi.cif.read_string(rotational.CHILD).sole_block()
    for key in (
        '_iso_displacivemode_ID',
        '_iso_displacivemodenorm_ID',
        '_iso_displacivemodematrix_col',
    ):
        rows = block.find([key])
        for index in reversed(range(len(rows))):
            if rows[index][0] == '11':
                rows.remove_row(index)
    block.set_pair('_iso_displacivemode_number', '10')
    for row in block.find(['_iso_deltacoordinate_ID', '_iso_deltacoordinate_value']):
        if row[0] == '11':
            row[1] = '0.00000'
    for row in block.find(['_atom_site_label', '_atom_site_fract_z']):
        if row[0] == 'O3_1_1':
            row[1] = '0.28050'
    return block.as_string()


def wish_reference_parent():
    """Undo the b-axis doubling in FullProf's printed WISH parent CIF."""
    source = rotational.ROOT / 'wish/fit/wish_parent.cif'
    parent = gemmi.cif.read_file(str(source)).find_block('Ho2BaCuO5')
    lengths = [Decimal(parent.find_value(f'_cell_length_{axis}').split('(')[0]) for axis in 'abc']
    lengths[1] /= 2
    lines = [
        'data_WISH_parent',
        "_space_group_name_H-M_alt 'P n m a'",
        '_space_group_IT_number 62',
        *(f'_cell_length_{axis} {length}' for axis, length in zip('abc', lengths, strict=True)),
        *(f'_cell_angle_{axis} 90' for axis in ('alpha', 'beta', 'gamma')),
        'loop_',
        '_atom_site_label',
        '_atom_site_type_symbol',
        '_atom_site_fract_x',
        '_atom_site_fract_y',
        '_atom_site_fract_z',
        '_atom_site_occupancy',
    ]
    for label, x, y, z, occupancy, element in parent.find([
        '_atom_site_label',
        '_atom_site_fract_x',
        '_atom_site_fract_y',
        '_atom_site_fract_z',
        '_atom_site_occupancy',
        '_atom_site_type_symbol',
    ]):
        if label.endswith('_1'):
            lines.append(f'{label[:-2]} {element} {x} {2 * Decimal(y) % 1:.5f} {z} {occupancy}')
    return '\n'.join(lines) + '\n'


if __name__ == '__main__':
    (rotational.ROOT / 'cosio-reduced-displacive.cif').write_text(reduced_displacive_capture())
    (rotational.ROOT / 'wish/reference-parent.cif').write_text(wish_reference_parent())
