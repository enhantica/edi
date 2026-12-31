# SPDX-License-Identifier: BSD-3-Clause
"""Small faults of loading: alike block names, remarks, title bytes and packed counts."""

from __future__ import annotations

import warnings
from pathlib import Path

import edi
import pytest

CIF = """data_same
_space_group_name_H-M_alt 'F m -3 m'
_cell_length_a {a}
_cell_length_b {a}
_cell_length_c {a}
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
_atom_site_B_iso_or_equiv
A1 {element} 0 0 0 1 0.5
"""

# The columns of the ILL's LaSrFeO4 list: h k l F2 su, the dataset code and five numbers not read.
INT = """LaSrFeO4 nuclear
(3i4,2F14.4,i5,4f8.2)
  0.83000   1   0
   1   0   1        2.2486        0.1761    1   12.81    0.00    0.00    0.00
  -1  -1  -8        0.9327        0.2404    1   34.98    0.00    0.00    0.00{remark}
   2   0   0        3.1000        0.3000{code}
"""

# Counts and uncertainties of 2theta 10 to 10.5 in 0.1 degree steps, in the manual's ESD fields.
GSAS = (
    '{title}\nBANK 1 6 2 CONST 1000.0 10.0 0 0 ESD\n'
    + ''.join(f'{100 + i:8d}{10 + i:8d}' for i in range(5))
    + '\n'
    + f'{105:8d}{15:8d}'
    + '\n'
)


def _write(path: Path, text: str) -> Path:
    path.write_bytes(text.encode('latin-1'))
    return path


def test_a_loaded_structure_that_replaces_another_is_said(tmp_path: Path) -> None:
    nickel = _write(tmp_path / 'ni.cif', CIF.format(a=3.52, element='Ni'))
    copper = _write(tmp_path / 'cu.cif', CIF.format(a=3.61, element='Cu'))
    project = edi.Project()
    with warnings.catch_warnings():
        warnings.simplefilter('error')
        project.structures.add_from_cif_path(nickel)
        project.structures.add_from_cif_path(nickel)
    with pytest.warns(match="another structure named 'same', and the loaded one replaces it"):
        project.structures.add_from_cif_path(copper)
    assert project.structures['same'].cell.length_a.value == 3.61


@pytest.mark.parametrize('lost', ['free', 'uncertainty', 'start_value', 'bond cutoff'])
def test_a_reloaded_structure_says_what_goes_with_the_old_one(tmp_path: Path, lost: str) -> None:
    nickel = _write(tmp_path / 'ni.cif', CIF.format(a=3.52, element='Ni'))
    project = edi.Project()
    project.structures.add_from_cif_path(nickel)
    count = len(project.structures)
    held = project.structures['same']
    length = held.cell.length_a
    if lost == 'free':
        length.free = True
    elif lost == 'uncertainty':
        length.uncertainty = 0.002
    elif lost == 'start_value':
        length.start_value = 3.5
    else:
        held.geom.bond_distance_inc = 0.3
    # Raised as an error, the warning comes before anything is replaced.
    with warnings.catch_warnings():
        warnings.simplefilter('error')
        with pytest.raises(UserWarning, match="another structure named 'same'"):
            project.structures.add_from_cif_path(nickel)
    kept = project.structures['same'].cell.length_a
    assert (kept.free, kept.uncertainty, kept.start_value) == (
        length.free,
        length.uncertainty,
        length.start_value,
    )
    assert project.structures['same'].geom.bond_distance_inc == held.geom.bond_distance_inc
    with pytest.warns(match='Free marks and settings'):
        project.structures.add_from_cif_path(nickel)
    assert project.structures['same'].cell.length_a.free is False
    assert len(project.structures) == count


def test_an_empty_name_is_the_default_name(tmp_path: Path) -> None:
    copper = CIF.format(a=3.61, element='Cu').replace('data_same', 'data_structure')
    path = _write(tmp_path / 'cu.cif', copper)
    project = edi.Project()
    # Nothing goes with the empty structure of a new project.
    with warnings.catch_warnings():
        warnings.simplefilter('error')
        project.structures.add_from_cif_path(path)
    assert project.structures.names == ['structure']
    project = edi.Project()
    project.structures[''].cell.length_a = 3.52
    with pytest.warns(match="another structure named 'structure'"):
        project.structures.add_from_cif_path(path)
    assert project.structures.names == ['structure']


def test_two_structures_of_one_name_stay_after_a_rename(tmp_path: Path) -> None:
    project = edi.Project()
    project.structures.add_from_cif_path(
        _write(tmp_path / 'ni.cif', CIF.format(a=3.52, element='Ni'))
    )
    project.structures['same'].name = 'nickel'
    project.structures.add_from_cif_path(
        _write(tmp_path / 'cu.cif', CIF.format(a=3.61, element='Cu'))
    )
    assert {'nickel', 'same'} <= set(project.structures.names)


def _crystal(path: Path) -> edi.BraggPdExperiment:
    return edi.ExperimentFactory.from_data_path(
        name='x', data_path=path, sample_form='single crystal', radiation_probe='neutron'
    )


@pytest.mark.parametrize(
    'remark', ['', ' <- Dubious reflection', ' ! weak', '  # 3 weak', ' 3 weak', '-Dubious']
)
def test_a_remark_after_a_reflections_numbers_is_passed_over(tmp_path: Path, remark: str) -> None:
    path = _write(tmp_path / 'list.int', INT.format(remark=remark, code='    1'))
    assert list(_crystal(path).refln.intensity_meas) == [2.2486, 0.9327, 3.1]


@pytest.mark.parametrize('remark', ['', ' 3 weak'])
def test_touching_columns_stay_apart_before_a_remark(tmp_path: Path, remark: str) -> None:
    row = f'{-10:4d}{-12:4d}{14:4d}{123456789.1234:14.4f}{12345678.1234:14.4f}{1:5d}'
    row += f'{12.81:8.2f}{0:8.2f}{0:8.2f}{0:8.2f}{remark}\n'
    path = _write(tmp_path / 'list.int', INT.format(remark='', code='') + row)
    refln = _crystal(path).refln
    at = list(refln.intensity_meas).index(123456789.1234)
    assert (refln.index_h[at], refln.index_k[at], refln.index_l[at]) == (-10, -12, 14)
    assert refln.intensity_meas_su[at] == 12345678.1234


def test_a_full_code_column_stays_apart_before_a_remark(tmp_path: Path) -> None:
    row = f'{1:4d}{0:4d}{1:4d}{2.2486:14.4f}{123456789.1234:14.4f}{12345:5d}'
    row += f'{12.0:8.2f}{0:8.2f}{0:8.2f}{0:8.2f} weak\n'
    header = ''.join(INT.splitlines(keepends=True)[:3])
    path = _write(tmp_path / 'list.int', header + row)
    assert list(_crystal(path).refln.intensity_meas_su) == [123456789.1234]


@pytest.mark.parametrize('tail', ['   12.81    0.0x    0.00    0.00', '   12.81 weak'])
def test_a_damaged_number_in_a_declared_column_is_refused(tmp_path: Path, tail: str) -> None:
    path = _write(tmp_path / 'list.int', INT.format(remark='', code='    1' + tail))
    with pytest.raises(edi.IoError, match=r'line 6: .* is not a valid number'):
        _crystal(path)


def test_a_number_that_begins_a_remark_is_no_dataset_code(tmp_path: Path) -> None:
    text = (
        'title\n(3i4,2F14.4)\n0.83\n   1   0   1        2.2486        0.1761 5.5 weak\n'
        '   2   0   0        3.1000        0.3000\n'
    )
    assert list(_crystal(_write(tmp_path / 'list.int', text)).refln.intensity_meas) == [
        2.2486,
        3.1,
    ]


def test_a_word_in_place_of_the_dataset_code_is_refused(tmp_path: Path) -> None:
    path = _write(tmp_path / 'list.int', INT.format(remark='', code='    x'))
    with pytest.raises(edi.IoError, match="line 6: 'x' is not a valid number"):
        _crystal(path)


@pytest.mark.parametrize(
    'title',
    [
        'Sample at 50 K',
        'Sample\0\x01\x9b\0 at 50 K',
        'Sample\x1a at 50 K',
        'BANK\x011 6 2 CONST 0 0 0 0 ESD, 50 K',
    ],
)
def test_a_gsas_title_may_hold_any_byte(tmp_path: Path, title: str) -> None:
    path = _write(tmp_path / 'data.gsas', GSAS.format(title=title))
    kind = {'beam_mode': 'constant wavelength', 'radiation_probe': 'neutron'}
    data = edi.ExperimentFactory.from_data_path(name='x', data_path=path, **kind).data
    assert list(data.two_theta) == pytest.approx([10.0, 10.1, 10.2, 10.3, 10.4, 10.5])
    assert list(data.intensity_meas) == [100, 101, 102, 103, 104, 105]
    scan = tmp_path / 'scan'
    scan.mkdir()
    copy = scan / edi._edi._copy_scan_file(str(path), str(scan))
    assert b'\0' not in copy.read_bytes()
    again = edi.ExperimentFactory.from_data_path(name='x', data_path=copy, **kind).data
    assert list(again.intensity_meas_su) == [10, 11, 12, 13, 14, 15]


def test_packed_intensities_that_rise_keep_their_start_step_and_end(tmp_path: Path) -> None:
    rows = ''.join(' '.join(str(100 + 4 * i + j) for j in range(4)) + '\n' for i in range(20))
    path = _write(tmp_path / 'packed.xye', '0.5 0.01 1.29\n' + rows)
    with pytest.warns(match='read as start, step and end'):
        experiment = edi.ExperimentFactory.from_data_path(
            name='x', data_path=path, beam_mode='constant wavelength', radiation_probe='neutron'
        )
    assert list(experiment.data.intensity_meas) == list(range(100, 180))
    assert list(experiment.data.two_theta) == pytest.approx([0.5 + 0.01 * i for i in range(80)])


@pytest.mark.parametrize('remark', ['', ' weak'])
def test_a_row_one_place_off_its_columns_is_refused(tmp_path: Path, remark: str) -> None:
    row = f'{-10:4d}{-12:4d}{14:4d}{12345.67:8.2f}{1234.56:8.2f}{1:4d}{remark}\n'
    header = 'title\n(3i4,2f8.2,i4)\n1.5 0 0\n'
    path = _write(tmp_path / 'list.int', header + row)
    assert list(_crystal(path).refln.intensity_meas) == [12345.67]
    for moved in (' ' + row, row[1:]):
        path = _write(tmp_path / 'moved.int', header + row + moved)
        with pytest.raises(edi.IoError, match='line 5'):
            _crystal(path)


def test_a_remark_after_numbers_written_free_of_their_columns(tmp_path: Path) -> None:
    text = 'title\n(3i4,2f8.2,i4)\n1.5 0 0\n1 0 0 523.1 4.2 1 seen twice\n'
    refln = _crystal(_write(tmp_path / 'list.int', text)).refln
    assert (list(refln.intensity_meas), list(refln.intensity_meas_su)) == ([523.1], [4.2])


@pytest.mark.parametrize('first', ['0.5 0.01 0.89', '10 0.1 12.9'])
def test_a_table_of_four_columns_is_no_packed_stream(tmp_path: Path, first: str) -> None:
    rows = ''.join(f'{11.5 + i} {100 + i} 1.25 {7 + i}\n' for i in range(30))
    path = _write(tmp_path / 'table.xye', f'{first}\n{rows}')
    with pytest.raises(edi.IoError, match='30 lines of more than three numbers'):
        edi.ExperimentFactory.from_data_path(
            name='x', data_path=path, beam_mode='constant wavelength', radiation_probe='neutron'
        )
