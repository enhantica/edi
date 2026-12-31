# SPDX-License-Identifier: BSD-3-Clause
"""Small faults of loading: alike block names, remarks, title bytes and tables."""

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
    with pytest.warns(match="another structure named 'same', and the loaded one replaced it"):
        project.structures.add_from_cif_path(copper)
    assert project.structures['same'].cell.length_a.value == 3.61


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


@pytest.mark.parametrize('remark', ['', ' <- Dubious reflection', ' ! weak', '  # 3 weak'])
def test_a_remark_after_a_reflections_numbers_is_passed_over(tmp_path: Path, remark: str) -> None:
    path = _write(tmp_path / 'list.int', INT.format(remark=remark, code='    1'))
    assert list(_crystal(path).refln.intensity_meas) == [2.2486, 0.9327, 3.1]


def test_a_word_in_place_of_the_dataset_code_is_refused(tmp_path: Path) -> None:
    path = _write(tmp_path / 'list.int', INT.format(remark='', code='    x'))
    with pytest.raises(edi.IoError, match="line 6: 'x' is not a valid number"):
        _crystal(path)


@pytest.mark.parametrize('title', ['Sample at 50 K', 'Sample\0\x01\x9b\0 at 50 K'])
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


def test_a_table_under_three_numbers_is_no_start_step_and_end(tmp_path: Path) -> None:
    rows = ''.join(f'{1 + i / 10:.1f} {100 + i} {10 + i % 3} {i}\n' for i in range(30))
    path = _write(tmp_path / 'table.xye', '0.5 0.01 0.9\n' + rows)
    with pytest.warns(match='31 lines, 1 point read'):
        experiment = edi.ExperimentFactory.from_data_path(
            name='x', data_path=path, beam_mode='constant wavelength', radiation_probe='neutron'
        )
    assert list(experiment.data.two_theta) == [0.5]
