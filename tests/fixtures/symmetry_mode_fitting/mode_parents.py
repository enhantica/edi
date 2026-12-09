"""CoSiO and WISH parent references and signed inverse amplitudes."""

from decimal import Decimal
from pathlib import Path

import gemmi

from tests.fixtures.magnetic_pnma import reference
from tests.fixtures.symmetry_mode_fitting import rotational

RECORD = (rotational.ROOT / 'parent-record.cif').read_text()


def prepare(root, measured):
    root = Path(root)
    (root / 'mixed/structures/spectator.edi').write_text(
        RECORD.replace('data_parent-record-control', 'data_spectator', 1)
    )
    reference.project(
        root / 'parent-record', RECORD, measured.replace('\ncosio ', '\nparent-record-control ')
    )
    # Both sites of Pm-3m sit on fixed Wyckoff positions. Occupancy can
    # still vary, which makes the staged removal observable on a refusal.
    fixed = (rotational.ROOT / 'fixed-sites.cif').read_text()
    reference.project(
        root / 'no-displacement', fixed, measured.replace('\ncosio ', '\nfixed-sites ')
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
