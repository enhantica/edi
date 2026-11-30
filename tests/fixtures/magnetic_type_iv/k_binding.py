from fractions import Fraction
from pathlib import Path

TABLE = Path(__file__).with_name('k-consumers.tsv')
CASES = [
    row.split('\t') for row in TABLE.read_text().splitlines() if row and not row.startswith('#')
]


def model(api, period, centred):
    parent = "'I m m m'" if centred else "'P 1'"
    number = 71 if centred else 1
    anti = '2 x+1/2,y+1/2,z+1/2,-1\n' if centred else ''
    prior = '1' if centred else '0'
    return api.StructureFactory.from_cif_str(
        f"""data_period
_edi.schema_version 3
_cell.length_a 4
_cell.length_b 5
_cell.length_c 6
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m 'P 1'
_parent_space_group.name_H-M_alt {parent}
_parent_space_group.IT_number {number}
_parent_space_group.child_transform_Pp_abc '{period}a,b,c;0,0,0'
loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
loop_
_space_group_symop_magn_centering.id
_space_group_symop_magn_centering.xyz
1 x,y,z,+1
{anti}loop_
_parent_propagation_vector.id
_parent_propagation_vector.kxkykz
q {prior},0,0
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
Co1 Co a .13 .23 .31 1 .17 Biso
""",
    )


def edit(structure, route, written):
    if route == 'row':
        structure.parent_propagation_vector['q'].kxkykz = written
    elif route == 'mapping':
        structure.parent_propagation_vector = {'q': written}
    else:
        structure.parent_propagation_vector = [('q', written)]


def binding_mismatches(api):
    """Exercise every data row and binding actor even when some reject incorrectly."""
    mismatches = []
    for label, written, expected, period, admission, routes in CASES:
        for route in ('row', 'mapping', 'pairs'):
            structure = model(api, period, routes == 'centred')
            prior = structure.parent_propagation_vector['q'].kxkykz
            try:
                edit(structure, route, written)
            except (ValueError, RuntimeError) as exc:
                if admission != 'refuse' or 'needs a magnetic cell too large to count' not in str(
                    exc
                ):
                    mismatches.append(f'{label}/{route} refused with {exc}')
                if structure.parent_propagation_vector['q'].kxkykz != prior:
                    mismatches.append(f'{label}/{route} published a refused edit')
            else:
                actual = structure.parent_propagation_vector['q'].kxkykz
                if admission == 'refuse':
                    mismatches.append(f'{label}/{route} admitted {actual}')
                elif tuple(map(Fraction, actual.split(','))) != tuple(
                    map(Fraction, expected.split(','))
                ):
                    mismatches.append(f'{label}/{route} published {actual} instead of {expected}')
    return mismatches
