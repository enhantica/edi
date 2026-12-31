# SPDX-License-Identifier: BSD-3-Clause
"""An experiment CIF may hold other data blocks beside the measurement."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi

SOURCE = Path(__file__).parents[1] / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
MEASUREMENT = """data_scan
_edi_edi.schema_version 3
_edi_experiment_type.sample_form powder
_edi_experiment_type.beam_mode 'constant wavelength'
_diffrn_radiation.probe neutron
_edi_experiment_type.scattering_type bragg
_edi_peak.type cwl-gaussian
_edi_peak.broad_gauss_u 0
_edi_peak.broad_gauss_v 0
_edi_peak.broad_gauss_w 0.15
_edi_peak.cutoff_fwhm 5
_diffrn_radiation_wavelength.value 1.5406
_pd_calib.2theta_offset 0.123
_pd_phase_block.id lbco
_pd_phase_block.scale 2.3
loop_
_pd_meas.2theta_scan
_pd_meas.intensity_total
_pd_meas.intensity_total_su
10 21 2
11 24 3
12 26 4
"""


def test_the_blocks_around_the_measurement_are_passed_over(tmp_path: Path) -> None:
    folder = tmp_path / 'project'
    shutil.copytree(SOURCE, folder)
    (folder / 'experiments/scan.cif').write_text(
        f'data_publication\n_audit.note before\n{MEASUREMENT}\ndata_later\n_audit.note after\n'
    )
    project = edi.Project.load(str(folder))
    assert 'scan' in project.experiments.names
    assert not {'publication', 'later'} & set(project.experiments.names)
    assert project.experiments['scan'].instrument.calib_twotheta_offset.value == 0.123
