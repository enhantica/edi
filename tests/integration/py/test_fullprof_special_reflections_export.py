# SPDX-License-Identifier: BSD-3-Clause
"""Special reflections survive an export to FullProf and the way back.

FullProf's news of 5 March 2003 and 15 May 2014 give the rows: h k l nvk, then D-HG^2, D-HL, Shift
and two more terms, each with its code, at the end of a pattern's profile parameters, at most 200
for a phase. fp2k 8.50 applies a row only to the exact indices it generated, (1 1 1) but not
(-1 1 1), so every equivalent has to be there.
"""

import itertools
from pathlib import Path

import edi
import numpy as np
import pytest

_PHASE = """data_phase
_edi.schema_version 3
_space_group.name_h_m '{group}'
_space_group.coord_system_code {code}
_cell.length_a 5.46
_cell.length_b {b}
_cell.length_c {c}
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.adp_type
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
Ca Ca a Biso 0 0 0 1 0.5
"""
_BANK = """data_bank
_edi.schema_version 6
_experiment_type.sample_form powder
_experiment_type.scattering_type bragg
_experiment_type.beam_mode time-of-flight
_experiment_type.radiation_probe neutron
_peak_profile.cutoff_widths 12
_peak_profile.function tof_jorgensen_von_dreele
_instrument.calib_d_to_tof_linear 5000
_instrument.calib_d_to_tof_offset 9.25
_instrument.calib_d_to_tof_quadratic 0
_instrument.calib_d_to_tof_reciprocal 0
_instrument.setup_twotheta_bank 92
_instrument_profile.broad_gauss_sigma_0 25
_instrument_profile.broad_gauss_sigma_1 60
_instrument_profile.broad_gauss_sigma_2 4
_instrument_profile.broad_lorentz_gamma_0 2
_instrument_profile.broad_lorentz_gamma_1 4
_instrument_profile.broad_lorentz_gamma_2 0
_instrument_profile.rise_alpha_0 0
_instrument_profile.rise_alpha_1 0.15
_instrument_profile.decay_beta_0 0.05
_instrument_profile.decay_beta_1 0.09
loop_
_linked_structure.structure_id
_linked_structure.scale
phase 1000
_background.type line-segment
loop_
_background.id
_background.position
_background.intensity
1 8000 10
2 16490 10
"""
_STRAIN = """loop_
_microstructure.structure_id
_microstructure.size_model
_microstructure.strain_model
_microstructure.strain_mixing
phase none stephens 0
loop_
_microstructure_strain_coefficient.structure_id
_microstructure_strain_coefficient.basis_label
_microstructure_strain_coefficient.value
phase S400 100
phase S040 200
phase S004 300
"""
_ROWS = """loop_
_special_reflection.structure_id
_special_reflection.index_h
_special_reflection.index_k
_special_reflection.index_l
_special_reflection.broad_gauss_sigma_0
_special_reflection.broad_lorentz_gamma_0
_special_reflection.calib_d_to_tof_offset
"""


def _project(rows, *, orthorhombic=False):
    project = edi.Project(name='special')
    group, code, b, c = (
        ('P m m m', '.', 4.6, 4.2) if orthorhombic else ('F m -3 m', '1', 5.46, 5.46)
    )
    phase = _PHASE.format(group=group, code=code, b=b, c=c)
    if orthorhombic:
        phase = phase.replace('_space_group.coord_system_code .\n', '')
    project.structures.add_from_cif_str(phase)
    listed = ''.join('phase ' + ' '.join(map(str, row)) + '\n' for row in rows)
    bank = edi.ExperimentFactory.from_cif_str(
        _BANK + (_STRAIN if orthorhombic else '') + _ROWS + listed
    )
    project.experiments.add(bank)
    grid = np.arange(8000.0, 16500.0, 10.0)
    bank.data = edi.PdTofData(
        time_of_flight=grid,
        intensity_meas=np.full(grid.size, 10.0),
        intensity_meas_su=np.full(grid.size, 3.0),
    )
    return project


def _written(pcr):
    """Nsp_Ref, and the rows FullProf reads: the last lines of the phase's profile parameters."""
    lines = Path(pcr).read_text(encoding='utf-8').splitlines()
    count = int(lines[next(i for i, text in enumerate(lines) if 'Nsp_Ref' in text) + 1].split()[3])
    end = next(i for i, text in enumerate(lines) if text.startswith('! 2Th1/TOF1'))
    return count, [[float(word) for word in text.split()] for text in lines[end - count : end]]


def _held(project):
    return [
        (
            (row.index_h, row.index_k, row.index_l),
            row.broad_gauss_sigma_0.value,
            row.broad_lorentz_gamma_0.value,
            row.calib_d_to_tof_offset.value,
        )
        for row in project.experiments[0].special_reflections
    ]


def test_every_equivalent_is_written_and_joined_again(tmp_path):
    rows = [(-1, 1, 1, 3000.5, 20.25, -30.75), (2, 0, 0, -10.5, 0, 15)]
    project = _project(rows)
    project.experiments[0].special_reflections[0].calib_d_to_tof_offset.free = True
    pcr = project.export('FullProf', str(tmp_path / 'out'))

    count, written = _written(pcr)
    corners = set(itertools.product((1, -1), repeat=3))
    faces = {
        tuple(2 * sign * (axis == k) for k in range(3)) for axis in range(3) for sign in (1, -1)
    }
    assert count == len(corners) + len(faces) == 14, (
        'Every equivalent of both reflections has a row'
    )
    assert {tuple(row[:3]) for row in written[:8]} == corners, (
        'The first reflection has all eight of its equivalents'
    )
    assert {tuple(row[:3]) for row in written[8:]} == faces, (
        'The second reflection has all six of its equivalents'
    )
    for row in written:
        terms = rows[0][3:] if tuple(row[:3]) in corners else rows[1][3:]
        assert row[3] == 0, 'The rows name no propagation vector'
        assert (row[4], row[6], row[8]) == pytest.approx(terms, rel=1e-12), (
            "Each equivalent has its reflection's two widths and shift"
        )
        assert row[10:] == [0, 0, 0, 0], 'The two terms edi has no value for stay zero'
    # One code for the free shift of all eight, none for the held terms.
    assert len({row[9] for row in written[:8]}) == 1 and written[0][9] != 0, (
        'The free shift has one code in all its rows'
    )
    assert all(row[5] == row[7] == 0 for row in written) and all(
        row[9] == 0 for row in written[8:]
    ), 'Terms that are held have no code'

    back = edi.Project.load(str(pcr))
    assert _held(back) == [(row[:3], *row[3:]) for row in rows], (
        'Reading the file joins the equivalents again'
    )
    special = back.experiments[0].special_reflections
    assert [row.calib_d_to_tof_offset.free for row in special] == [True, False], (
        'The free shift is still free and the held one held'
    )


def test_rows_follow_an_anisotropic_strain(tmp_path):
    rows = [(1, 0, 1, 900.0, 30.0, 25.0)]
    pcr = _project(rows, orthorhombic=True).export('FullProf', str(tmp_path / 'out'), fixed=True)
    text = Path(pcr).read_text(encoding='utf-8')
    assert text.index('Lorentzian strain') < text.index('Special reflections'), (
        'The strain block stands before the special reflections'
    )
    count, written = _written(pcr)
    assert count == 4, 'The orthorhombic reflection has four equivalents'
    assert {tuple(row[:3]) for row in written} == {
        (1, 0, 1),
        (-1, 0, -1),
        (-1, 0, 1),
        (1, 0, -1),
    }, 'The rows are the four equivalents of 101'
    assert _held(edi.Project.load(str(pcr))) == [((1, 0, 1), 900.0, 30.0, 25.0)], (
        'The rows are read behind a strain block too'
    )


def test_more_rows_than_fullprof_holds_are_refused(tmp_path):
    # A general reflection of m-3m has 48 equivalents, so five need 240 rows.
    rows = [(h, k, 1, 100.0, 0, 0) for h, k in ((5, 3), (7, 3), (7, 5), (9, 3), (9, 5))]
    target = tmp_path / 'out'
    with pytest.raises((edi.IoError, ValueError, RuntimeError), match='240 rows'):
        _project(rows).export('FullProf', str(target), fixed=True)
    assert not target.exists(), 'A refused export leaves no folder'


def test_gsas_ii_refuses_what_it_cannot_hold(tmp_path):
    held, moved = _project([(1, 1, 1, 0, 0, 0)]), _project([(1, 1, 1, 0, 0, 25)])
    assert held.export('GSAS-II', str(tmp_path / 'held'), fixed=True), (
        'A row that changes nothing does not stop the export'
    )
    with pytest.raises((edi.IoError, ValueError, RuntimeError), match='single reflection'):
        moved.export('GSAS-II', str(tmp_path / 'out'), fixed=True)
