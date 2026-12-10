"""Small signed cells for parent setting and propagation-vector admission."""

from itertools import starmap
from math import acos, degrees, hypot
from pathlib import Path

from tests.fixtures.magnetic_pnma import commensurate


def child_document(parent, *, written=True, native=False, setting_claim=None):
    """Author a signed P_S1 child with an independently specified parent frame."""
    centred = parent.startswith('centred')
    alternate_origin = parent in {'origin-one', 'origin-two'}
    symbol, number = (
        ('I m m m', 71) if centred else ('P n n n', 48) if alternate_origin else ('P 1', 1)
    )
    period = 1 if centred else 2
    wave = '0,0,1' if centred else '1/2,0,0'
    reverse = 'x+1/2,y+1/2,z+1/2,-1' if centred else 'x+1/2,y,z,-1'
    child_map = 'a,b,c;0,0,0' if centred else '2a,b,c;0,0,0'
    # The standard P_S1 reversing translation is c/2. Map it to the authored anti-translation.
    bns_map = 'a,b,a+b+c;0,0,0' if centred else 'b,c,a;0,0,0'
    position = '.123 .234 .345' if alternate_origin else '0 0 0'
    site = 'm' if alternate_origin else 'a'
    parent_setting = (
        f'_space_group.coord_system_code {2 if parent == "origin-two" else 1}abc\n'
        if alternate_origin
        else ''
    )
    source = commensurate.structure(
        period=period,
        vectors=(wave,),
        centrings=('x,y,z,+1', reverse),
        parent=symbol,
        parent_number=number,
    )
    source = source.replace(f'{period}a,b,c;0,0,0', child_map, 1)
    source = source.replace('_parent_space_group.transform_Pp_abc "a,b,c;0,0,0"\n', '')
    if parent == 'centred-numeric' or alternate_origin:
        source = source.replace(f'_parent_space_group.name_H-M_alt "{symbol}"\n', '')
    if not written:
        source = source.replace(
            f'loop_\n_parent_propagation_vector.id\n_parent_propagation_vector.kxkykz\n1 {wave}\n',
            '',
        )
    bns = '_space_group_magn.number_BNS 1.3\n_space_group_magn.name_BNS "P_S1"\n'
    if setting_claim is not None:
        bns += f'_parent_space_group.transform_Pp_abc "{setting_claim}"\n'
    if native:
        bns += (
            'loop_\n_space_group_magn_transforms.id\n_space_group_magn_transforms.Pp_abc\n'
            f'_space_group_magn_transforms.source\n1 "{bns_map}" BNS\n'
        )
    else:
        source = commensurate.magnetic_cif(source).replace(
            '_parent_space_group.reference_setting standard\n_parent_space_group.derived false\n',
            '',
        )
        bns += f'_space_group_magn.transform_BNS_Pp_abc "{bns_map}"\n'
    operator_loop = 'loop_\n_space_group_symop_magn_operation.id'
    source = source.replace(operator_loop, bns + operator_loop, 1)
    if parent == 'centred-recordless':
        return source
    return (
        source
        + f"""_edi_parent_identity.record
;
{child_map}
data_parent_identity
_edi.schema_version 3
_space_group.name_h_m "{symbol}"
_space_group.it_number {number}
{parent_setting}_cell.length_a 4
_cell.length_b 5
_cell.length_c 6
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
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
A Co {site} {position} 1 .17 Biso
;
"""
    )


def quotient_child(parent, *, written=None, alias=False, record=False, shear=False):
    """Signed half-translation witnesses in bases chosen from parent lattice arithmetic."""
    centred = parent == 'face-centred'
    period = 26 if parent == 'long-primitive' else 2
    if centred:
        symbol, number = 'F m -3 m', 225
        transform = (
            '2b+2c,1/2a+2b+5/2c,1/2a+1/2b;0,0,0' if shear else '2b+2c,1/2a+1/2c,1/2a+1/2b;0,0,0'
        )
        # Parent conventional lengths 4. The primitive axes have two half entries each.
        basis = ((0, 8, 8), (2, 8, 10) if shear else (2, 0, 2), (2, 2, 0))
    else:
        symbol, number = 'P 1', 1
        transform = f'{period}a,b,c;0,0,0'
        basis = ((4 * period, 0, 0), (0, 5, 0), (0, 0, 6))
    lengths = list(starmap(hypot, basis))
    angles = [
        degrees(
            acos(
                sum(a * b for a, b in zip(basis[i], basis[j], strict=True))
                / (lengths[i] * lengths[j])
            )
        )
        for i, j in ((1, 2), (0, 2), (0, 1))
    ]
    quotation = (
        '_iso_parent-to-child.transform_Pp_abc'
        if alias
        else '_parent_space_group.child_transform_Pp_abc'
    )
    source = f"""data_cosio
_cell_length_a {lengths[0]:.15g}
_cell_length_b {lengths[1]:.15g}
_cell_length_c {lengths[2]:.15g}
_cell_angle_alpha {angles[0]:.15g}
_cell_angle_beta {angles[1]:.15g}
_cell_angle_gamma {angles[2]:.15g}
_space_group_name_H-M_alt 'P 1'
_space_group_IT_number 1
_space_group_magn.number_BNS 1.3
_space_group_magn.name_BNS P_S1
_space_group_magn.transform_BNS_Pp_abc 'b,c,a;0,0,0'
_parent_space_group.name_H-M_alt '{symbol}'
_parent_space_group.IT_number {number}
{quotation} '{transform}'
loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
2 x+1/2,y,z,-1
loop_
_atom_site_label
_atom_site_type_symbol
_atom_site_fract_x
_atom_site_fract_y
_atom_site_fract_z
Co1 Co 0 0 0
loop_
_atom_site_moment.label
_atom_site_moment.crystalaxis_x
_atom_site_moment.crystalaxis_y
_atom_site_moment.crystalaxis_z
Co1 0 0 1
"""
    if written:
        source += (
            'loop_\n_parent_propagation_vector.id\n_parent_propagation_vector.kxkykz\n'
            f'1 {written}\n'
        )
    if record:
        source += f"""_edi_parent_identity.record
;
{transform}
data_parent_identity
_edi.schema_version 3
_space_group.name_h_m 'P 1'
_space_group.it_number 1
_cell.length_a 4
_cell.length_b 5
_cell.length_c 6
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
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
Co1 Co a 0 0 0 1 0 Biso
;
"""
    return source


def doubled_c_child(
    *, syntax='standard', declaration='canonical', record=False, written=False, named=True
):
    """Write one Co site in a doubled c cell, with optional equivalent affine spellings."""
    source = Path(__file__).with_name('doubled_c_numeric_parent.mcif').read_text()
    canonical_tag = '_parent_space_group.child_transform_Pp_abc'
    alias_tag = '_iso_parent-to-child.transform_Pp_abc'
    origin = '0,0,1/4' if syntax == 'origin' else '0,0,0'
    canonical = 'a,b,2c;' + origin
    spelling = {
        'standard': canonical,
        'basis': 'a,b,4c/2;0,0,0',
        'origin': 'a,b,2c;0,0,1/2-1/4',
        'malformed': 'a,b,4c/0;0,0,0',
        'disagreement': 'a,b,2c;0,0,1/4',
    }[syntax]
    declarations = {
        'canonical': f"{canonical_tag} '{spelling}'",
        'alias': f"{alias_tag} '{spelling}'",
        'both': f"{canonical_tag} '{spelling}'\n{alias_tag} '{canonical}'",
    }
    source = source.replace(f"{canonical_tag} 'a,b,2c;0,0,0'", declarations[declaration])
    if named:
        source = source.replace(
            '_parent_space_group.IT_number 1',
            "_parent_space_group.name_H-M_alt 'P 1'\n_parent_space_group.IT_number 1",
        )
    if syntax == 'origin':
        source = source.replace('Co1 Co .125 .25 .1875', 'Co1 Co .125 .25 .0625')
    if written:
        source += (
            'loop_\n_parent_propagation_vector.id\n_parent_propagation_vector.kxkykz\n1 0,0,1/2\n'
        )
    if record:
        source += f"""_edi_parent_identity.record
;
{canonical}
data_parent_identity
_edi.schema_version 3
_space_group.name_h_m 'P 1'
_space_group.it_number 1
_cell.length_a 4
_cell.length_b 5
_cell.length_c 6
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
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
Co1 Co a .125 .25 .375 1 0 Biso
;
"""
    return source
