"""Site symmetries, atom rows and magnetic groups of a project written for GSAS-II."""

import math

import pytest

from tests.fixtures.project_exports import powder
from tests.system.py.test_gsas_project_export import (
    assert_refused,
    cosio_magnetic_source,
    exported,
    records,
)

# The operations of Pn'ma' (62.448) are those of Pnma with time reversal on the n glide, the a glide
# and the screw axes along a and c. The mirror, the screw axis along b and the inversion keep it out.
PRIMED = (
    'x+1/2,-y+1/2,-z+1/2',
    '-x+1/2,-y,z+1/2',
    '-x+1/2,y+1/2,z+1/2',
    'x+1/2,y,-z+1/2',
)
TENSOR = (0.011, 0.012, 0.013, 0.001, 0.002, 0.003)


def edited_cosio(directory, *changes):
    source = cosio_magnetic_source(directory, free_j2=False)
    path = source / 'structures/salt.edi'
    text = path.read_text()
    for before, after in changes:
        assert text.count(before) == 1, f'The source structure holds "{before}" once'
        text = text.replace(before, after)
    path.write_text(text)
    return source


def tensor_loop(label, values):
    tags = ''.join(f'_atom_site_aniso.adp_{index}\n' for index in powder.TENSOR_INDICES)
    return f'\nloop_\n_atom_site_aniso.id\n{tags}{label} {" ".join(values)}\n'


def triclinic_source(directory, values):
    structure = powder.phase_text(group='P 1').replace(' Uiso', ' Uani', 1)
    structure = structure.replace('0.5 b 1', '0.5 a 1')
    return powder.write_project(directory, structure=structure + tensor_loop('Na1', values))


def test_gsas_atom_rows_of_an_orthorhombic_phase(tmp_path):
    source = edited_cosio(tmp_path / 'source', ('c 4 1 0.466()', 'c 4 1() 0.466()'))
    phase = records(exported(source, tmp_path / 'copy'))['Phases']['salt']
    _, ct, cs, cia = phase['General']['AtomPtrs']
    # Flags: F occupancy, X position, U displacement. Multiplicities and site symmetries of Pnma are
    # those of the International Tables: 4a -1, 4c .m. and 8d 1.
    expected = {
        'Co1': ('U', '-1', 4, 0.269),
        'Co2': ('X', 'm(y)', 4, 0.269),
        'Si': ('FXU', 'm(y)', 4, 0.466),
        'O1': ('XU', 'm(y)', 4, 0.778),
        'O2': ('XU', 'm(y)', 4, 0.642),
        'O3': ('XU', '1', 8, 0.917),
    }
    rows = {row[ct - 1]: row for row in phase['Atoms']}
    assert list(rows) == list(expected), 'The sites keep their order'
    for label, (flags, symmetry, multiplicity, b_iso) in expected.items():
        row = rows[label]
        assert row[ct + 1] == flags, f'{label}: the flags name the values that are free'
        assert row[cs : cs + 2] == [symmetry, multiplicity], (
            f'{label}: the site symmetry and multiplicity follow the Wyckoff position'
        )
        assert row[cia] == 'I', f'{label}: the displacement is isotropic'
        assert row[cia + 1] == pytest.approx(b_iso / (8 * math.pi**2), rel=1e-9), (
            f'{label}: Uiso is Biso divided by 8 pi squared'
        )


def test_gsas_site_symmetries_of_a_hexagonal_phase(tmp_path):
    # P 63/m m c has 2a (-3m.) at the origin and 2c (-6m2) at 1/3, 2/3, 1/4. GSAS-II's symbol
    # ends with the orientation.
    structure = powder.phase_text(group='P 63/m m c')
    structure = structure.replace('_cell.angle_gamma 90', '_cell.angle_gamma 120')
    structure = structure.replace('0.5 0.5 0.5 b', '0.33333 0.66667 0.25 c')
    source = powder.write_project(tmp_path / 'source', structure=structure)
    phase = records(exported(source, tmp_path / 'copy'))['Phases']['salt']
    _, ct, cs, _ = phase['General']['AtomPtrs']
    sites = {row[ct - 1]: row[cs : cs + 2] for row in phase['Atoms']}
    assert sites == {'Na1': ['-3m(100)', 2], 'Cl1': ['-6m2(100)', 2]}, (
        'Both sites have multiplicity two and the symmetry of their Wyckoff position'
    )


def test_gsas_writes_a_free_displacement_tensor(tmp_path):
    source = triclinic_source(tmp_path / 'source', [f'{value}()' for value in TENSOR])
    phase = records(exported(source, tmp_path / 'copy'))['Phases']['salt']
    _, ct, _, cia = phase['General']['AtomPtrs']
    row = next(row for row in phase['Atoms'] if row[ct - 1] == 'Na1')
    assert (row[ct + 1], row[cia]) == ('U', 'A'), 'The tensor is refined and anisotropic'
    assert row[cia + 2 : cia + 8] == pytest.approx(TENSOR, rel=1e-9), (
        'The six U values are written in the order 11, 22, 33, 12, 13, 23'
    )


def test_gsas_refuses_a_partly_free_displacement_tensor(tmp_path):
    values = [f'{TENSOR[0]}()', *map(str, TENSOR[1:])]
    source = triclinic_source(tmp_path / 'source', values)
    reason = r'Na1: .*anisotropic displacements \(U11, U22, U33, U12, U13, U23\)'
    assert_refused(source, tmp_path / 'copy', reason)


def test_gsas_refuses_a_site_with_one_of_two_coordinates_free(tmp_path):
    source = edited_cosio(tmp_path / 'source', ('0.2809() 0.25 0.9836()', '0.2809() 0.25 0.9836'))
    assert_refused(source, tmp_path / 'copy', r'Co2: .*coordinates \(x, z\)')


def test_gsas_writes_the_spin_flips_of_a_primed_magnetic_group(tmp_path):
    source = edited_cosio(
        tmp_path / 'source',
        ('number_BNS 62.441', 'number_BNS 62.448'),
        ('name_BNS Pnma', "name_BNS Pn'ma'"),
        ('_space_group_magn.name_UNI Pnma.1\n', ''),
        *((f' {operation},+1', f' {operation},-1') for operation in PRIMED),
    )
    phase = records(exported(source, tmp_path / 'copy'))['Phases']['salt magnetic']
    group = phase['General']['SGData']
    assert (group['MagSpGrp'], group['MagPtGp']) == ("P n' m a'", "m'mm'"), (
        'GSAS-II names the group by the primed glide planes'
    )
    # GSAS-II lists the identity, the n glide, the mirror and the screw axis along c, and then each
    # of them times the inversion. A moment is an axial vector, so its sign is the flip times the
    # determinant of the rotation.
    flips = [1, -1, 1, -1, 1, -1, 1, -1]
    determinants = [1, -1, -1, 1, -1, 1, 1, -1]
    assert list(group['SpnFlp']) == flips, 'The primed operations reverse the spin'
    assert list(group['MagMom']) == [
        flip * determinant for flip, determinant in zip(flips, determinants, strict=True)
    ], 'The moment signs include the determinant of each rotation'
    ct = phase['General']['AtomPtrs'][1]
    assert [row[ct - 1 : ct + 1] for row in phase['Atoms']] == [
        ['Co1', 'Co+2'],
        ['Co2', 'Co+2'],
    ], 'The magnetic phase holds the two sites with a moment, each as its ion'


def test_gsas_refuses_a_magnetic_site_with_a_displacement_tensor(tmp_path):
    source = edited_cosio(tmp_path / 'source', ('c 4 1 0.269 Biso', 'c 4 1 0.003 Uani'))
    path = source / 'structures/salt.edi'
    values = ['0.003', '0.004', '0.005', '0', '0.0001', '0']
    path.write_text(path.read_text() + tensor_loop('Co2', values))
    assert_refused(source, tmp_path / 'copy', r'Co2: .*isotropic sites only')
