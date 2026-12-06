"""Instrument admission and transfer must preserve the effective model."""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

import edi
import pytest

FIXTURES = Path(__file__).resolve().parents[2] / 'fixtures'
HEADER = """data_bank
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.scattering_type bragg
_experiment_type.radiation_probe neutron
_peak.cutoff_fwhm 12
"""
CW = """_experiment_type.beam_mode 'constant wavelength'
_peak.type cwl-tch-pseudo-voigt-fcj
_instrument.setup_wavelength 1.54056
_instrument.calib_twotheta_offset 0.125
_peak.broad_gauss_u 0.007
_peak.broad_gauss_v -0.003
_peak.broad_gauss_w 0.027
_peak.broad_lorentz_x 0
_peak.broad_lorentz_y 0.019
_peak.asym_fcj_1 0.039
_peak.asym_fcj_2 0.039
"""
TOF = """_experiment_type.beam_mode 'time-of-flight'
_instrument.calib_d_to_tof_linear 34622.11
_instrument.calib_d_to_tof_offset 8
_instrument.calib_d_to_tof_quadratic 14.96
_instrument.setup_twotheta_bank 90
_peak.broad_gauss_sigma_0 25
_peak.broad_gauss_sigma_1 150
_peak.broad_gauss_sigma_2 0
_peak.broad_gauss_size 0
_peak.broad_gauss_strain 0
_peak.rise_alpha_0 0
_peak.rise_alpha_1 0.1272
_peak.decay_beta_0 0.026
_peak.decay_beta_1 0.008
"""
CROSSOVER = """_instrument.calib_d_to_tof_law crossover
_instrument.calib_d_to_tof_thermal_offset 2.5
_instrument.calib_d_to_tof_thermal_linear 34600
_instrument.calib_d_to_tof_thermal_reciprocal 9
_instrument.calib_crossover_position 1.264
_instrument.calib_crossover_width 2.363
_peak.rise_epithermal_0 1.4705
_peak.decay_epithermal_0 2.483
_peak.rise_epithermal_1 -0.8533
_peak.decay_epithermal_1 9.298
_peak.rise_thermal_0 7.387
_peak.decay_thermal_0 27.18
_peak.rise_thermal_1 4.0124
_peak.decay_thermal_1 4.733
"""
LOCKED = """_instrument_file.name source.cif
_instrument_file.locked yes
loop_
_instrument_file_item.tag
_instrument_file_item.value
"""


@pytest.mark.parametrize('selection', ['cwl-gaussian', edi.PeakProfileTypeEnum.CWL_GAUSSIAN, None])
def test_locked_resolution_rejects_profile_replacement(selection):
    experiment = edi.ExperimentFactory.from_cif_str(HEADER + CW)
    experiment.instrument_locked = True
    fitted = experiment.peak.type, experiment.peak.asym_fcj_1.value
    with pytest.raises((edi.IoError, ValueError, RuntimeError), match=r'(?i)lock'):
        experiment.peak.type = selection
    assert (experiment.peak.type, experiment.peak.asym_fcj_1.value) == fitted, (
        'A refused profile edit must preserve the original type and locked aperture.'
    )
    assert experiment.instrument_locked, 'Refusing a profile change must preserve the lock.'
    experiment.instrument_locked = False
    experiment.peak.type = selection


@pytest.mark.parametrize(
    ('body', 'tag', 'value'),
    [
        (CW, '_instrument.calib_twotheta_offset', 0.125),
        (TOF + '_peak.type tof-jorgensen\n', '_instrument.calib_d_to_tof_offset', 8),
        (
            TOF
            .replace(
                '_instrument.calib_d_to_tof_quadratic 14.96',
                '_instrument.calib_d_to_tof_quadratic 0',
            )
            .replace('_peak.rise_alpha_1 0.1272', '_peak.rise_alpha_1 0')
            .replace('_peak.decay_beta_0 0.026', '_peak.decay_beta_0 0')
            .replace('_peak.decay_beta_1 0.008', '_peak.decay_beta_1 0')
            + '_peak.type tof-jorgensen\n'
            + CROSSOVER,
            '_instrument.calib_d_to_tof_thermal_offset',
            2.5,
        ),
        (CW, '_peak.broad_gauss_size', 0.125),
        (CW, '_unknown.instrument_item', 2),
    ],
    ids=['cw-zero', 'tof-zero', 'tof-thermal-zero', 'sample-width', 'unknown'],
)
def test_native_lock_admission_refuses_ineligible_provenance(body, tag, value):
    with pytest.raises(
        (edi.IoError, ValueError, RuntimeError), match=r'(?i)(instrument|offset|lock)'
    ):
        edi.ExperimentFactory.from_cif_str(HEADER + body + LOCKED + f"'{tag}' {value}\n")


@pytest.mark.parametrize('mixed', [False, True], ids=['instrument-only', 'mixed-blocks'])
def test_sparse_cif_applies_only_supplied_instrument_values(tmp_path, mixed):
    source = tmp_path / 'sparse.cif'
    structure = (FIXTURES / 'instrument_resolution/ceria.cif').read_text() if mixed else ''
    sparsity = CW.replace('_instrument.setup_wavelength 1.54056\n', '')
    source.write_text(structure + '\n' + HEADER + sparsity)
    receiver = edi.ExperimentFactory.from_cif_str(HEADER + CW)
    receiver.instrument.setup_wavelength.value = 1.422
    receiver.peak.broad_gauss_w.value = 0.012
    receiver.load_instrument_file(str(source))
    assert receiver.peak.broad_gauss_w.value == pytest.approx(0.027), (
        'The valid instrument block must transfer its explicitly supplied width.'
    )
    assert receiver.instrument.setup_wavelength.value == 1.422, (
        'An absent CIF wavelength must preserve the existing wavelength.'
    )
    receiver.instrument.setup_wavelength.free = True
    assert receiver.instrument.setup_wavelength.free, 'The absent item must remain editable.'


def test_instrument_replacement_discards_previous_correction(tmp_path):
    receiver = edi.ExperimentFactory.from_cif_str(
        HEADER + CW + '_instrument_file.name previous.irf\n_peak_correction.broad_gauss_w 0.077\n'
    )
    source = tmp_path / 'replacement.cif'
    source.write_text(HEADER + CW)
    receiver.load_instrument_file(str(source))
    project = edi.Project(name='replacement')
    project.experiments.clear()
    project.experiments.add(receiver)
    save = tmp_path / 'saved'
    project.save_as(save)
    text = (save / 'experiments/bank.edi').read_text()
    assert '_peak_correction.broad_gauss_w' not in text, (
        'An earlier PCR correction must not change the effective width of a replacement file.'
    )


@pytest.mark.parametrize(
    ('profile', 'format_suffix', 'diagnostic'),
    [
        ('tof-pseudo-voigt', '.irf', r'(?i)(pseudo.voigt|profile)'),
        ('tof-jorgensen', '.instprm', r'(?i)(jorgensen|profile)'),
        ('cw-displacement', '.instprm', r'(?i)displacement'),
        ('cw-transparency', '.instprm', r'(?i)transparency'),
        ('cw-table', '.irf', r'(?i)(wavelength|asymmetry|polarization|aperture|res.?4)'),
    ],
)
def test_standalone_export_refuses_to_drop_effective_calibration(
    tmp_path, profile, format_suffix, diagnostic
):
    if profile == 'cw-table':
        body = CW + (
            '_peak.resolution_kind table\nloop_\n_peak_table.two_theta\n'
            '_peak_table.broad_gauss_fwhm\n_peak_table.broad_lorentz_fwhm\n'
            '40 0.1 0.04\n80 0.2 0.06\n'
        )
    elif profile.startswith('cw-'):
        field = profile.removeprefix('cw-')
        body = CW + f'_instrument.calib_sample_{field} 0.217\n'
    else:
        body = TOF + f'_peak.type {profile}\n'
        if profile == 'tof-pseudo-voigt':
            body += '_peak.broad_lorentz_gamma_0 4\n_peak.broad_lorentz_gamma_1 0\n'
            body += '_peak.broad_lorentz_gamma_2 0\n'
    experiment = edi.ExperimentFactory.from_cif_str(HEADER + body)
    target = tmp_path / f'instrument{format_suffix}'
    with pytest.raises((edi.IoError, ValueError, RuntimeError), match=diagnostic):
        experiment.save_instrument_file(str(target))
    assert not target.exists(), 'A refused standalone export must not leave a partial file.'


@pytest.mark.parametrize('failure', ['rounded-zero', 'very-fine', 'no-valid-width', 'high-only'])
def test_maud_refuses_unusable_conversion_without_hanging(tmp_path, failure):
    text = (FIXTURES / 'maud_asymmetry/shared.par').read_text()
    if failure in {'rounded-zero', 'very-fine'}:
        neighbour = '20.0000001' if failure == 'rounded-zero' else '20.000001'
        text += f'\nloop_\n_pd_meas_position\n20\n{neighbour}\n150\n'
    if failure == 'no-valid-width':
        text = text.replace('0.00252935\n0.002716717\n0.002312246', '-1\n0\n0')
    if failure == 'high-only':
        text = text.replace('_range_min 0', '_range_min 100').replace(
            '_range_max 0', '_range_max 120'
        )
    source = tmp_path / 'invalid.par'
    source.write_text(text)
    code = """
import sys
import edi

bank = edi.ExperimentFactory.from_scratch(
    name='bank', beam_mode='constant wavelength', radiation_probe='xray'
)
try:
    bank.load_instrument_file(sys.argv[1])
except (edi.IoError, ValueError, RuntimeError) as error:
    print(error)
else:
    raise SystemExit(4)
"""
    completed = subprocess.run(
        [sys.executable, '-c', code, str(source)],
        timeout=0.8,
        capture_output=True,
        text=True,
        check=False,
        env={**os.environ, 'OMP_NUM_THREADS': '1'},
    )
    assert completed.returncode == 0 and completed.stdout.strip(), (
        f'An unusable MAUD conversion must promptly refuse with a diagnostic: {failure}.'
    )


def test_pdcif_calibration_loop_transfers_supplied_powers(tmp_path):
    source = tmp_path / 'powers.cif'
    sparsity = TOF.replace('_instrument.calib_d_to_tof_linear 34622.11\n', '')
    sparsity = sparsity.replace('_instrument.calib_d_to_tof_quadratic 14.96\n', '')
    sparsity = sparsity.replace('_instrument.calib_d_to_tof_offset 8\n', '')
    source.write_text(
        HEADER + sparsity + '_peak.type tof-jorgensen\n'
        'loop_\n_pd_calib_d_to_tof.power\n_pd_calib_d_to_tof.coeff\n'
        '0 17.25\n1 31654.25\n2 -0.75\n'
    )
    receiver = edi.ExperimentFactory.from_cif_str(HEADER + TOF + '_peak.type tof-jorgensen\n')
    receiver.load_instrument_file(str(source))
    instrument = receiver.instrument
    assert instrument.calib_d_to_tof_linear.value == 31654.25, (
        'The first pdCIF TOF power must supply the linear conversion.'
    )
    assert instrument.calib_d_to_tof_quadratic.value == -0.75, (
        'The second pdCIF TOF power must supply the quadratic conversion.'
    )
    instrument.calib_d_to_tof_offset.free = True
    assert instrument.calib_d_to_tof_offset.value == 17.25, (
        'The zeroth power must transfer the offset without locking it.'
    )
