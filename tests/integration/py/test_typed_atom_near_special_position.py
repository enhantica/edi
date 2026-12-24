"""An atom typed near a special position goes onto it when read from Python.

By hand, group 194, a 4.148: 0.33 0.67 is 0.005774 a = 0.024 A from 1/3 2/3 1/4, the
position 2c. 0.3 0.7 is 0.24 A away and stays.
"""

import warnings

import edi
import pytest

STRUCTURE = """data_mnte
_cell_length_a 4.148
_cell_length_b 4.148
_cell_length_c 6.711
_cell_angle_alpha 90
_cell_angle_beta 90
_cell_angle_gamma 120
_space_group_name_H-M_alt 'P 63/m m c'
loop_
_atom_site_label
_atom_site_type_symbol
_atom_site_fract_x
_atom_site_fract_y
_atom_site_fract_z
_atom_site_occupancy
_atom_site_B_iso_or_equiv
Mn1 Mn 0 0 0 1 0.5
X1 Te {x} {y} 0.25 1 0.5
"""


def read(way, tmp_path, x, y):
    """Return atom X1 and the messages that name it."""
    text = STRUCTURE.format(x=x, y=y)
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        if way == 'from_cif_str':
            structure = edi.StructureFactory.from_cif_str(text)
        else:
            path = tmp_path / 'mnte.cif'
            path.write_text(text, encoding='utf-8')
            structure = edi.StructureFactory.from_cif_path(path)
    messages = [str(warning.message) for warning in caught]
    return structure.atom_sites['X1'], [message for message in messages if 'X1' in message]


@pytest.mark.parametrize('way', ['from_cif_str', 'from_cif_path'])
def test_typed_thirds_go_onto_the_axis_and_are_reported(tmp_path, way: str) -> None:
    site, messages = read(way, tmp_path, '0.33', '0.67')
    point = [site.fract_x.value, site.fract_y.value, site.fract_z.value]
    assert point == pytest.approx([1 / 3, 2 / 3, 1 / 4], abs=1e-12), (
        'The atom is on the threefold axis'
    )
    assert site.wyckoff_letter == 'c', 'The atom has the letter of its position'
    named = [m for m in messages if all(part in m for part in ('0.33', '0.67', '2c'))]
    assert len(named) == 1, 'One warning names the atom, its typed values and the position'


@pytest.mark.parametrize('way', ['from_cif_str', 'from_cif_path'])
def test_typed_atom_far_from_the_axis_stays(tmp_path, way: str) -> None:
    site, messages = read(way, tmp_path, '0.3', '0.7')
    point = [site.fract_x.value, site.fract_y.value, site.fract_z.value]
    assert point == pytest.approx([0.3, 0.7, 0.25], abs=1e-12), 'The atom stays where it was typed'
    assert site.wyckoff_letter == 'h', 'The atom has the letter of its position'
    assert not messages, 'Nothing is reported for an atom that stays'
