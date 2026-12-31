"""An atom typed near a special position goes onto it when read from Python.

By hand, group 194, a 4.148: 0.33 0.67 is 0.005774 a = 0.024 A from 1/3 2/3 1/4, the
position 2c. 0.3 0.7 is 0.24 A away and does not go there: at z = 1/4 it is on the mirror
plane of 6h, whose first form is x 2x 1/4, so it is given at one of its symmetry images.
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
X2 Te 0.31 0.72 0.13 1 0.5
"""

# The generators of P 63/m m c in the International Tables, beside the lattice translations.
GENERATORS = [
    lambda x, y, z: (-y, x - y, z),
    lambda x, y, z: (-x, -y, z + 0.5),
    lambda x, y, z: (y, x, -z),
    lambda x, y, z: (-x, -y, -z),
]


def same_point(first, second):
    """Whether two points are the same but for whole cells."""
    steps = [a - b for a, b in zip(first, second, strict=True)]
    return all(abs(step - round(step)) < 1e-9 for step in steps)


def images(point):
    """Return every symmetry image of a point in the cell."""
    found, waiting = [], [tuple(point)]
    while waiting:
        image = waiting.pop()
        if not any(same_point(image, known) for known in found):
            found.append(image)
            waiting += [generator(*image) for generator in GENERATORS]
    return found


def coordinates(site):
    return [site.fract_x.value, site.fract_y.value, site.fract_z.value]


def read(way, tmp_path, x, y):
    """Return the atoms and the messages that name X1 or X2."""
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
    named = [message for message in messages if 'X1' in message or 'X2' in message]
    return structure.atom_sites, named


@pytest.mark.parametrize('way', ['from_cif_str', 'from_cif_path'])
def test_typed_thirds_go_onto_the_axis_and_are_reported(tmp_path, way: str) -> None:
    sites, messages = read(way, tmp_path, '0.33', '0.67')
    site = sites['X1']
    assert coordinates(site) == pytest.approx([1 / 3, 2 / 3, 1 / 4], abs=1e-12), (
        'The atom is on the threefold axis'
    )
    assert site.wyckoff_letter == 'c', 'The atom has the letter of its position'
    named = [m for m in messages if all(part in m for part in ('0.33', '0.67', '2c'))]
    assert len(named) == 1, 'One warning names the atom, its typed values and the position'


@pytest.mark.parametrize('way', ['from_cif_str', 'from_cif_path'])
def test_typed_atom_far_from_the_axis_stays(tmp_path, way: str) -> None:
    sites, messages = read(way, tmp_path, '0.3', '0.7')
    mirror = images((0.3, 0.7, 0.25))
    assert len(mirror) == 6, 'By the operators the typed point is on a position of six points'
    assert any(same_point(coordinates(sites['X1']), image) for image in mirror), (
        'The atom is still the typed one, at its place or at a symmetry image of it'
    )
    assert sites['X1'].wyckoff_letter == 'h', 'The atom is on the mirror plane, not on the axis'
    assert len(images((0.31, 0.72, 0.13))) == 24, 'By the operators the second point is general'
    assert coordinates(sites['X2']) == [0.31, 0.72, 0.13], 'A general atom keeps every typed digit'
    assert sites['X2'].wyckoff_letter == 'l', 'The second atom has the letter of its position'
    assert not messages, 'Nothing is reported for atoms that no rule brings to another place'
