# SPDX-License-Identifier: BSD-3-Clause
"""A time-of-flight phase's extinction survives an export to FullProf and the way back.

FullProf multiplies Extinc by its own |F|^2. That is nine times edi's in rhombohedral axes, and
the square of the factor when a file gives its occupancies in multiples. The factors in _FULLPROF
are FullProf's own: fp2k 8.50 on the exported rhombohedral case, with and without Extinc.
"""

import re
from pathlib import Path

import edi
import numpy as np
import pytest

_CUBIC = ("'F m -3 m'", '1', 5.46, 90, 'Ca Ca a 0 0 0', 'F F c 0.25 0.25 0.25')
_RHOMBOHEDRAL = ("'R -3 m'", 'r', 4.5, 60.5, 'Ca Ca a 0 0 0', 'F F c 0.24 0.24 0.24')
# Time of flight, and FullProf's intensity there with Extinc 100/9 over its intensity with none.
_FULLPROF = ((9605.0, 0.9488), (11270.0, 0.7861), (11355.0, 0.7768), (15990.0, 0.9086))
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
_instrument_profile.rise_alpha_0 0.2
_instrument_profile.rise_alpha_1 0.15
_instrument_profile.decay_beta_0 0.05
_instrument_profile.decay_beta_1 0.09
"""


def _project(phase, extinction):
    group, code, length, angle, *atoms = phase
    rows = '\n'.join(f'{atom} Biso 1 0.5' for atom in atoms)
    project = edi.Project(name='extinction')
    project.structures.add_from_cif_str(
        f'data_phase\n_edi.schema_version 3\n_space_group.name_h_m {group}\n'
        f'_space_group.coord_system_code {code}\n'
        + ''.join(f'_cell.length_{axis} {length}\n' for axis in 'abc')
        + ''.join(f'_cell.angle_{name} {angle}\n' for name in ('alpha', 'beta', 'gamma'))
        + 'loop_\n_atom_site.id\n_atom_site.type_symbol\n_atom_site.wyckoff_letter\n'
        '_atom_site.fract_x\n_atom_site.fract_y\n_atom_site.fract_z\n_atom_site.adp_type\n_atom_site.occupancy\n'
        f'_atom_site.adp_iso\n{rows}\n'
    )
    bank = edi.ExperimentFactory.from_cif_str(_BANK)
    bank.linked_structures.create(structure_id='phase', scale=1000)
    bank.linked_structures['phase'].extinction = extinction
    project.experiments.add(bank)
    grid = np.arange(8000.0, 16500.0, 5.0)
    bank.data = edi.PdTofData(
        time_of_flight=grid,
        intensity_meas=np.full(grid.size, 10.0),
        intensity_meas_su=np.full(grid.size, 3.0),
    )
    return project


def _extinc(pcr):
    """FullProf's Extinc and its code: the second column under the 'Scale Extinc' heading."""
    lines = Path(pcr).read_text(encoding='utf-8').splitlines()
    at = next(i for i, line in enumerate(lines) if line.startswith('! Scale Extinc'))
    return float(lines[at + 1].split()[1]), float(lines[at + 2].split()[1])


def _link(project):
    return project.experiments[0].linked_structures['phase']


@pytest.mark.parametrize('free', [False, True])
def test_extinction_is_written_and_read_back(tmp_path, free):
    project = _project(_CUBIC, 40.0)
    _link(project).extinction.free = free
    pcr = project.export('FullProf', str(tmp_path / 'out'))
    value, code = _extinc(pcr)
    assert value == pytest.approx(40.0, rel=1e-12), (
        'A cubic phase keeps the number of its extinction'
    )
    assert (code != 0) == free, 'Only a free extinction has a code'
    back = _link(edi.Project.load(str(pcr))).extinction
    assert back.value == pytest.approx(40.0, rel=1e-12), 'The extinction comes back with its value'
    assert back.free == free, 'The extinction comes back as free or held as it was'


def test_rhombohedral_axes_keep_the_extinction(tmp_path):
    pcr = _project(_RHOMBOHEDRAL, 100.0).export('FullProf', str(tmp_path / 'out'), fixed=True)
    assert _extinc(pcr)[0] == pytest.approx(100.0 / 9.0, rel=1e-12), (
        "FullProf's squared structure factor is nine times larger here"
    )
    back = edi.Project.load(str(pcr))
    assert _link(back).extinction.value == pytest.approx(100.0, rel=1e-12), (
        'Reading the file undoes the factor of nine'
    )

    # The factor each peak loses is FullProf's own for this file.
    def pattern(project):
        project.calculate()
        data = project.experiments[0].data
        return np.interp([row[0] for row in _FULLPROF], data.time_of_flight, data.intensity_calc)

    factors = pattern(back) / pattern(_project(_RHOMBOHEDRAL, 0.0))
    assert factors == pytest.approx([row[1] for row in _FULLPROF], rel=0.005), (
        "The peaks lose the intensity they lose in FullProf's own run"
    )


def test_extinc_follows_occupancies_given_in_multiples(tmp_path):
    pcr = Path(_project(_CUBIC, 40.0).export('FullProf', str(tmp_path / 'out'), fixed=True))
    # Occupancies twice as large double FullProf's F, so its Extinc is worth four times as much.
    text, count = re.subn(
        r'(?m)^((?:Ca Ca|F F) \S+ \S+ \S+ \S+ )(\S+)',
        lambda row: row[1] + repr(2 * float(row[2])),
        pcr.read_text(encoding='utf-8'),
    )
    assert count == 2, 'Both atom rows have a doubled occupancy'
    pcr.write_text(text, encoding='utf-8')
    link = _link(edi.Project.load(str(pcr)))
    assert link.scale.value == pytest.approx(4000.0, rel=1e-9), (
        'The scale takes the square of the doubled occupancy'
    )
    assert link.extinction.value == pytest.approx(160.0, rel=1e-9), (
        'The extinction takes the same factor as the scale'
    )
