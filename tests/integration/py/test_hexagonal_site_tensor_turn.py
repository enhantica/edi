"""A site moved to its letter's representative takes its displacement tensor with it."""

import edi
import gemmi
import pytest

from tests.fixtures.project_exports.powder import write_project

# The twofold axis through x,2x,0 of P 3 1 2 gives U12 = U22/2 and U23 = 0.
WRITTEN = (0.3, 0.6, 0.0)
REPRESENTATIVE = (0.3, -0.3, 0.0)
TENSOR = {'11': 0.031, '22': 0.0234, '33': 0.02, '12': 0.0117, '13': 0.002, '23': 0.0}
COMPONENTS = tuple(TENSOR)


def turned_tensor():
    """U' = R U R^T for each operation of the gemmi table that takes the point to x,-x,0.

    U refers to a*, b*, c*. With a* = b* the lengths cancel in every component of this group.
    """
    matrix = [
        [TENSOR['11'], TENSOR['12'], TENSOR['13']],
        [TENSOR['12'], TENSOR['22'], TENSOR['23']],
        [TENSOR['13'], TENSOR['23'], TENSOR['33']],
    ]
    found = []
    for operation in gemmi.SpaceGroup('P 3 1 2').operations():
        image = operation.apply_to_xyz(list(WRITTEN))
        if all(
            abs(a - b - round(a - b)) < 1e-9 for a, b in zip(image, REPRESENTATIVE, strict=True)
        ):
            r = [[value / operation.DEN for value in row] for row in operation.rot]
            found.append({
                key: sum(
                    r[int(key[0]) - 1][k] * matrix[k][m] * r[int(key[1]) - 1][m]
                    for k in range(3)
                    for m in range(3)
                )
                for key in COMPONENTS
            })
    assert len(found) == 2, 'Two operations give the image, since the site lies on a twofold axis'
    assert found[0] == pytest.approx(found[1], abs=1e-12), (
        'The written tensor has the symmetry of its site, so both operations turn it alike'
    )
    return found[0]


def structure(uncertainties):
    values = ' '.join(f'{TENSOR[key]:.4f}{uncertainties.get(key, "")}' for key in COMPONENTS)
    columns = ''.join(f'_atom_site_aniso.adp_{key}\n' for key in COMPONENTS)
    return f"""data_salt
_edi.schema_version 3
_space_group.name_h_m 'P 3 1 2'
_cell.length_a 5
_cell.length_b 5
_cell.length_c 7
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 120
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
A Co j 0.3 0.6 0 1 0.02 Uani
loop_
_atom_site_aniso.id
{columns}A {values}
"""


def cif():
    values = ' '.join(f'{TENSOR[key]:.4f}' for key in COMPONENTS)
    columns = ''.join(f'_atom_site_aniso_U_{key}\n' for key in COMPONENTS)
    return f"""data_salt
_space_group_name_H-M_alt 'P 3 1 2'
_cell_length_a 5
_cell_length_b 5
_cell_length_c 7
_cell_angle_alpha 90
_cell_angle_beta 90
_cell_angle_gamma 120
loop_
_atom_site_label
_atom_site_type_symbol
_atom_site_fract_x
_atom_site_fract_y
_atom_site_fract_z
_atom_site_occupancy
A Co 0.3 0.6 0 1
loop_
_atom_site_aniso_label
{columns}A {values}
"""


def tensor_of(model):
    return {key: getattr(model.atom_site_aniso[0], f'adp_{key}').value for key in COMPONENTS}


def position(model):
    site = model.atom_sites[0]
    return [site.fract_x.value, site.fract_y.value, site.fract_z.value]


@pytest.mark.parametrize('source', ['cif', 'project', 'zero-uncertainty'])
def test_site_and_tensor_move_to_the_representative(tmp_path, source):
    if source == 'cif':
        model = edi.StructureFactory.from_cif_str(cif())
    else:
        zero = dict.fromkeys(COMPONENTS, '(0)') if source == 'zero-uncertainty' else {}
        model = edi.Project.load(
            write_project(tmp_path / 'input', structure=structure(zero))
        ).structures[0]
    assert position(model) == pytest.approx(REPRESENTATIVE, abs=1e-9), (
        'The site takes the image x,-x,0 that its letter j describes'
    )
    # Four digits are written, so the exact tie U12 = U22/2 changes nothing here.
    assert tensor_of(model) == pytest.approx(turned_tensor(), abs=1e-9), (
        'The tensor turns by the operation that moves the site'
    )


def test_site_with_uncertainties_the_turn_would_mix_stays_as_written(tmp_path):
    # U'12 = U11 - U12 would need the covariance of two values, which the file does not give.
    stated = {'11': '(4)', '22': '(6)', '12': '(3)'}
    path = write_project(tmp_path / 'input', structure=structure(stated))
    model = edi.Project.load(path).structures[0]
    assert position(model) == pytest.approx(WRITTEN, abs=1e-12), (
        'The site stays at the image the file gives'
    )
    assert tensor_of(model) == pytest.approx(TENSOR, abs=1e-12), (
        'The tensor stays as the file gives it'
    )
    row = model.atom_site_aniso[0]
    assert [row.adp_11.uncertainty, row.adp_22.uncertainty] == pytest.approx([0.0004, 0.0006]), (
        'The stated uncertainties stay with their components'
    )
