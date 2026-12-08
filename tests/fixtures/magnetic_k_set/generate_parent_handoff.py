"""Generate closed-form parent-matching controls from inversion and body centring."""

from math import acos, degrees, sqrt
from pathlib import Path

OUT = Path(__file__).parent / 'published_same_star' / 'parents'


def block(name, lengths, angle, group, x, stabiliser='', magnetic=''):
    cell = '\n'.join(
        f'_cell.{key} {value}'
        for key, value in zip(
            ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma'),
            (*lengths, angle, angle, angle),
            strict=True,
        )
    )
    site_symmetry = '_atom_site.signed_site_symmetry\n' if stabiliser else ''
    stated = f" '{stabiliser}'" if stabiliser else ''
    return f"""data_{name}
_edi.schema_version 3
{cell}
_space_group.name_h_m '{group}'
{magnetic}
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
{site_symmetry}Fe1 Fe {x} 0 0 1 .2 Biso{stated}
"""


def description(parent, number, basis, k, inversion=''):
    return f"""_parent_space_group.name_H-M_alt '{parent}'
_parent_space_group.IT_number {number}
_parent_space_group.transform_Pp_abc 'a,b,c;0,0,0'
_parent_space_group.child_transform_Pp_abc '{basis};0,0,0'
loop_
_parent_propagation_vector.id
_parent_propagation_vector.kxkykz
k1 {k}
loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
{inversion or '2 x,y,z,-1'}
"""


def main():
    # Inversion and the half-cell anti-translation give x, -x, x+1/2, -x+1/2.
    # An admitted identity stabiliser keeps four images, even when x reaches zero.
    inverted = (
        description('P -1', 2, '2a,b,c', '1/2,0,0', '2 -x,-y,-z,+1')
        + """loop_
_space_group_symop_magn_centering.id
_space_group_symop_magn_centering.xyz
1 x,y,z,+1
2 x+1/2,y,z,-1
"""
    )
    # The body centring aliases the two conventional origin images in this primitive cell.
    # Each primitive vector has norm sqrt(12) and off-diagonal dot product -4.
    primitive = description(
        'I m -3 m', 229, '-1/2a+1/2b+1/2c,1/2a-1/2b+1/2c,1/2a+1/2b-1/2c', '0,0,0'
    )
    fixtures = {
        'orbit_parent': block('orbit_parent', (4, 5, 6), 90, 'P -1', 0),
        'orbit_special': block(
            'orbit_special', (8, 5, 6), 90, 'P 1', 0, 'x,y,z,+1;-x,-y,-z,+1', inverted
        ),
        'orbit_coincident': block(
            'orbit_coincident', (8, 5, 6), 90, 'P 1', 0, 'x,y,z,+1', inverted
        ),
        'orbit_close': block('orbit_close', (8, 5, 6), 90, 'P 1', 0.0000001, 'x,y,z,+1', inverted),
        'primitive_parent': block('primitive_parent', (4, 4, 4), 90, 'I m -3 m', 0),
        'primitive_child': block(
            'primitive_child', (sqrt(12),) * 3, degrees(acos(-1 / 3)), 'P 1', 0, magnetic=primitive
        ),
    }
    # x_parent = 2*x_child. The unchanged inverse images are .504 and .496.
    # After the fixed-orbit fit, they are .5000002 and .4999998, distinct admitted
    # images too far from the original points for exact discovery.
    pos_magnetic = inverted.replace('2 -x,-y,-z,+1', '2 -x+1/2,-y,-z,+1')
    fixtures.update({
        'positional_parent': block('positional_parent', (4, 5, 6), 90, 'P -1', 0.504).replace(
            'Fe1 Fe 0.504 0 0 1 .2 Biso', '_atom_site.wyckoff_letter\nFe1 Fe 0.504 0 0 1 .2 Biso i'
        ),
        'positional_wrong': block('positional_wrong', (4, 5, 6), 90, 'P -1', 0.5),
        'positional_start': block(
            'positional_child', (8, 5, 6), 90, 'P 1', 0.252, 'x,y,z,+1', pos_magnetic
        ),
        'positional_fitted': block(
            'positional_child', (8, 5, 6), 90, 'P 1', 0.2500001, 'x,y,z,+1', pos_magnetic
        ),
    })
    # The CIF-only branch holds y off the inversion centre, so the standard
    # format need not encode the native choice to keep a nearly coincident orbit.
    fixtures['positional_cif_parent'] = fixtures['positional_parent'].replace(
        '0.504 0 0', '0.504 0.001 0'
    )
    for name, text in fixtures.items():
        (OUT / f'{name}.edi').write_text(text, encoding='utf-8')
    # Standard magnetic CIF tags carry the same analytic general orbit. At
    # .2500001 inversion gives a distinct image even without the native site tag.
    fitted = fixtures['positional_fitted']
    names = {
        '_space_group.name_h_m': '_space_group_name_H-M_alt',
        '_atom_site.id': '_atom_site_label',
        '_atom_site.adp_iso': '_atom_site_B_iso_or_equiv',
    }
    rows = []
    for row in fitted.splitlines():
        key, _, _ = row.partition(' ')
        if key in {'_edi.schema_version', '_atom_site.signed_site_symmetry'}:
            continue
        if key == '_space_group.name_h_m':
            rows.append("_space_group_name_H-M_alt 'P -1'")
        elif key.startswith(('_cell.', '_atom_site.')):
            rows.append(row.replace(key, names.get(key, key.replace('.', '_', 1)), 1))
        else:
            rows.append(
                row.removesuffix(" 'x,y,z,+1'").replace('0.2500001 0 0', '0.2500001(3) 0.001 0')
                if row.startswith('Fe1 ')
                else row
            )
    magcif = '#\\#CIF_2.0\n' + '\n'.join(rows) + '\n'
    (OUT / 'positional_fitted.mcif').write_text(magcif, encoding='utf-8')


if __name__ == '__main__':
    main()
