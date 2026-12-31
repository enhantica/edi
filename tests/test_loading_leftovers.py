# SPDX-License-Identifier: BSD-3-Clause
"""Small faults of loading: alike block names and title bytes."""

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
