"""Instrument admission and transfer must preserve the effective model."""

from __future__ import annotations

import os
import re
import subprocess
import sys
from pathlib import Path

import edi
import gemmi
import pytest

from tests.fixtures import calibration_transitions as proof
from tests.fixtures import instrument_cif_source as witness
from tests.fixtures import instrument_source_banks as banks

FIXTURES = Path(__file__).resolve().parents[2] / 'fixtures'
HEADER = """data_bank
_edi.schema_version 6
_experiment_type.sample_form powder
_experiment_type.scattering_type bragg
_experiment_type.radiation_probe neutron
_peak_profile.cutoff_widths 12
"""
CW = """_experiment_type.beam_mode 'constant wavelength'
_peak_profile.function cwl_tch_pseudo_voigt_fcj
_instrument.setup_wavelength 1.54056
_instrument.calib_twotheta_offset 0.125
_instrument_profile.broad_gauss_u 0.007
_instrument_profile.broad_gauss_v -0.003
_instrument_profile.broad_gauss_w 0.027
_instrument_profile.broad_lorentz_x 0
_instrument_profile.broad_lorentz_y 0.019
_instrument_profile.asym_fcj_sl 0.039
_instrument_profile.asym_fcj_dl 0.039
"""
TOF = """_experiment_type.beam_mode 'time-of-flight'
_instrument.calib_d_to_tof_linear 34622.11
_instrument.calib_d_to_tof_offset 8
_instrument.calib_d_to_tof_quadratic 14.96
_instrument.setup_twotheta_bank 90
_instrument_profile.broad_gauss_sigma_0 25
_instrument_profile.broad_gauss_sigma_1 150
_instrument_profile.broad_gauss_sigma_2 0
_instrument_profile.rise_alpha_0 0
_instrument_profile.rise_alpha_1 0.1272
_instrument_profile.decay_beta_0 0.026
_instrument_profile.decay_beta_1 0.008
"""
CROSSOVER = """_instrument.calib_d_to_tof_law crossover
_instrument.calib_d_to_tof_thermal_offset 2.5
_instrument.calib_d_to_tof_thermal_linear 34600
_instrument.calib_d_to_tof_thermal_reciprocal 9
_instrument.calib_crossover_position 1.264
_instrument.calib_crossover_width 2.363
_instrument_profile.rise_time_epithermal_0 1.4705
_instrument_profile.decay_time_epithermal_0 2.483
_instrument_profile.rise_time_epithermal_1 -0.8533
_instrument_profile.decay_time_epithermal_1 9.298
_instrument_profile.rise_time_thermal_0 7.387
_instrument_profile.decay_time_thermal_0 27.18
_instrument_profile.rise_time_thermal_1 4.0124
_instrument_profile.decay_time_thermal_1 4.733
"""
LEGACY_SOURCE = """_instrument_file.name source.cif
_instrument_file.locked yes
loop_
_instrument_file_item.tag
_instrument_file_item.value
"""


@pytest.mark.parametrize(
    'selection',
    [pytest.param('cwl_gaussian', id='cwl-gaussian'), edi.PeakProfileTypeEnum.CWL_GAUSSIAN, None],
)
def test_legacy_locked_profile_can_be_replaced(selection):
    experiment = edi.ExperimentFactory.from_cif_str(HEADER + CW + '_instrument_file.locked yes\n')
    aperture = experiment.instrument_profile.asym_fcj_sl
    assert aperture.value == pytest.approx(0.039) and not aperture.free, (
        'The old lock must preserve the original fixed aperture when read.'
    )
    original = experiment.peak_profile.function
    experiment.peak_profile.function = selection
    assert experiment.peak_profile.function != original, (
        'The original FCJ profile must be replaceable immediately after reading the legacy tag.'
    )


@pytest.mark.parametrize(
    ('body', 'tag', 'value'),
    [
        (CW, '_instrument.calib_twotheta_offset', 0.125),
        (TOF + '_peak_profile.function tof_jorgensen\n', '_instrument.calib_d_to_tof_offset', 8),
        (
            TOF
            .replace(
                '_instrument.calib_d_to_tof_quadratic 14.96',
                '_instrument.calib_d_to_tof_quadratic 0',
            )
            .replace(
                '_instrument_profile.rise_alpha_1 0.1272', '_instrument_profile.rise_alpha_1 0'
            )
            .replace(
                '_instrument_profile.decay_beta_0 0.026', '_instrument_profile.decay_beta_0 0'
            )
            .replace(
                '_instrument_profile.decay_beta_1 0.008', '_instrument_profile.decay_beta_1 0'
            )
            + '_peak_profile.function tof_jorgensen\n'
            + CROSSOVER,
            '_instrument.calib_d_to_tof_thermal_offset',
            2.5,
        ),
        (CW, '_microstructure.size_gauss', 0.125),
        (CW, '_unknown.instrument_item', 2),
    ],
    ids=['cw-zero', 'tof-zero', 'tof-thermal-zero', 'sample-width', 'unknown'],
)
def test_legacy_source_refuses_ineligible_provenance(body, tag, value):
    with pytest.raises((edi.IoError, ValueError, RuntimeError), match=r'(?i)(instrument|offset)'):
        edi.ExperimentFactory.from_cif_str(HEADER + body + LEGACY_SOURCE + f"'{tag}' {value}\n")


def test_schema_three_instrument_load_writes_schema_six(tmp_path):
    legacy = tmp_path / 'legacy.cif'
    legacy.write_text(
        'data_bank\n'
        '_edi.schema_version 3\n'
        '_experiment_type.beam_mode "constant wavelength"\n'
        '_experiment_type.radiation_probe neutron\n'
        '_peak.type cwl-tch-pseudo-voigt\n'
        '_instrument.setup_wavelength 1.37\n'
        '_peak.broad_gauss_u 0.011\n'
        '_peak.broad_gauss_v -0.02\n'
        '_peak.broad_gauss_w 0.039\n'
        '_peak.broad_lorentz_x 0.024\n'
        '_peak.broad_lorentz_y 0.017\n'
    )
    receiver = edi.ExperimentFactory.from_cif_str(HEADER + CW)
    receiver.load_instrument_file(str(legacy))
    expected = (1.37, 0.011, -0.02, 0.039, 0.024, 0.017)

    def values(experiment):
        profile = experiment.instrument_profile
        return (
            experiment.instrument.setup_wavelength.value,
            profile.broad_gauss_u.value,
            profile.broad_gauss_v.value,
            profile.broad_gauss_w.value,
            profile.broad_lorentz_x.value,
            profile.broad_lorentz_y.value,
        )

    assert values(receiver) == pytest.approx(expected), (
        'A schema 3 instrument file must load each authored coefficient into the live instrument'
    )
    assert receiver.instrument_file == legacy.name, (
        'Loading a schema 3 file must retain its source.'
    )
    width = receiver.instrument_profile.broad_gauss_w
    assert width.free is False, 'The schema 3 Gaussian width must arrive fixed.'
    width.free = True
    assert width.free is True, 'The imported Gaussian width must remain editable.'
    current = tmp_path / 'current.cif'
    receiver.save_instrument_file(str(current))
    block = gemmi.cif.read_file(str(current)).sole_block()
    assert block.find_value('_edi.schema_version') == '6', (
        'The standalone instrument writer must declare schema 6'
    )
    assert (
        gemmi.cif.as_string(block.find_value('_peak_profile.function')) == 'cwl_tch_pseudo_voigt'
    ), 'The schema 6 instrument writer must persist the current profile function token'
    assert block.find_value('_peak.broad_gauss_w') is None, (
        'The schema 6 instrument writer must omit the retired width item'
    )
    assert float(block.find_value('_instrument_profile.broad_gauss_w')) == expected[3], (
        'The schema 6 instrument writer must use the current item for W'
    )
    reopened = edi.ExperimentFactory.from_cif_str(HEADER + CW)
    reopened.load_instrument_file(str(current))
    assert values(reopened) == pytest.approx(expected), (
        'The saved schema 6 file must load the same incoming instrument coefficients'
    )


def test_instrument_replacement_clears_the_previous_width_correction(tmp_path):
    project = witness.make_project(
        witness.cif_text(witness.CW_LAW, {})
        + '_instrument_file.name previous.irf\n_peak_correction.broad_gauss_w 0.077\n',
        tof=False,
    )
    receiver = project.experiment
    receiver.data = edi.PdCwlData(**proof.CW_OBSERVATIONS)
    source = proof.write_cw_irf(tmp_path / 'replacement.irf', replacement=True)
    receiver.load_instrument_file(str(source))
    save = tmp_path / 'saved'
    project.save_as(save)
    saved = edi.Project.load(save).experiment
    proof.assert_replacement_instrument(saved, source)
    proof.assert_cw_observations(saved)
    block = proof.native_block(save, 'bank')
    assert block.find_value('_peak_correction.broad_gauss_w') is None, (
        'The former PCR correction must not alter the replacement instrument width'
    )


@pytest.mark.parametrize(
    ('profile', 'format_suffix', 'diagnostic'),
    [
        pytest.param(
            'tof_pseudo_voigt',
            '.irf',
            r'(?i)(pseudo.voigt|profile)',
            id='tof-pseudo-voigt-.irf-(?i)(pseudo.voigt|profile)',
        ),
        pytest.param(
            'tof_jorgensen',
            '.instprm',
            r'(?i)(jorgensen|profile)',
            id='tof-jorgensen-.instprm-(?i)(jorgensen|profile)',
        ),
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
            '_instrument_profile.kind table\nloop_\n_instrument_profile_table.two_theta\n'
            '_instrument_profile_table.broad_gauss_fwhm\n_instrument_profile_table.broad_lorentz_fwhm\n'
            '40 0.1 0.04\n80 0.2 0.06\n'
        )
    elif profile.startswith('cw-'):
        field = profile.removeprefix('cw-')
        body = CW + f'_instrument.calib_sample_{field} 0.217\n'
    else:
        body = TOF + f'_peak_profile.function {profile}\n'
        if profile == 'tof_pseudo_voigt':
            body += (
                '_instrument_profile.broad_lorentz_gamma_0 4\n'
                '_instrument_profile.broad_lorentz_gamma_1 0\n'
                '_instrument_profile.broad_lorentz_gamma_2 0\n'
            )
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


MAUD_INSTRUMENT_END = '#end_subordinateObject_Diffraction Instrument\n'
MAUD_END = MAUD_INSTRUMENT_END + '#end_subordinateObject_lab\n'


def _maud_source(tmp_path, tail):
    """Write a device inside MAUD's object markers and `tail`; give the lines before the tail."""
    device = banks.maud_device('tube', wavelength=1.054, active=False)
    text = (
        f'data_sample\n#subordinateObject_lab\n#subordinateObject_Diffraction Instrument\n{device}'
    )
    source = tmp_path / 'device.par'
    source.write_text(text + tail)
    return str(source), text.count('\n')


def _xray_bank():
    return edi.ExperimentFactory.from_scratch(
        name='bank', beam_mode='constant wavelength', radiation_probe='xray'
    )


# A CIF loop names its columns and fills whole rows, and a CIF name has one value. MAUD ends each
# object with a marker of the object's own name. Each tail breaks one of these rules on the given
# line of the tail, counted from 1; the wording pins the present messages.
@pytest.mark.parametrize(
    ('tail', 'line', 'message'),
    [
        ('loop_\n' + MAUD_END, 1, 'a loop names no columns'),
        ('loop_\n1.5\n' + MAUD_END, 1, 'a loop has values and no column names'),
        ('loop_\n_extra_a\n_extra_b\n' + MAUD_END, 1, 'the loop of _extra_a has no values'),
        (
            'loop_\n_extra_a\n_extra_b\n1 2\n3\n' + MAUD_END,
            1,
            'the loop of _extra_a has 3 values, which do not fill its 2 columns',
        ),
        ('_extra_item\n' + MAUD_END, 1, '_extra_item has no value'),
        ('_extra_item 1 2\n' + MAUD_END, 1, 'a value stands without a name'),
        (
            '_diffrn_radiation_type neutron\n' + MAUD_END,
            1,
            '_diffrn_radiation_type is declared twice',
        ),
        ('#subordinateObject_\n' + MAUD_END, 1, '#subordinateObject_ has no object name'),
        (
            '#end_subordinateObject_Detector\n' + MAUD_END,
            1,
            "#end_subordinateObject_detector closes while the object 'diffraction instrument' is",
        ),
        (
            '#subordinateObject_Detector\n' + MAUD_END,
            2,
            "#end_subordinateObject_diffraction instrument closes while the object 'detector' is",
        ),
        (
            MAUD_END + '#end_subordinateObject_lab\n',
            3,
            '#end_subordinateObject_lab closes no open object',
        ),
        (
            MAUD_END + MAUD_INSTRUMENT_END,
            3,
            '#end_subordinateObject_diffraction instrument closes no open Instrument',
        ),
        ('# end\n', 1, "the Instrument's object is not closed before the file ends"),
        (
            '#subordinateObject_Detector\n',
            1,
            "the object 'detector' is not closed before the instrument ends",
        ),
        (MAUD_INSTRUMENT_END, 1, "the object 'lab' is not closed before the file ends"),
        (
            MAUD_INSTRUMENT_END + 'data_next\n',
            2,
            "the object 'lab' is not closed before the block ends",
        ),
    ],
    ids=[
        'loop-without-names',
        'loop-of-values-only',
        'loop-without-values',
        'loop-with-a-short-row',
        'item-without-value',
        'value-without-name',
        'item-given-twice',
        'object-without-name',
        'end-of-another-object',
        'inner-object-left-open',
        'end-without-object',
        'end-without-instrument',
        'instrument-open-at-file-end',
        'inner-object-open-at-file-end',
        'data-set-open-at-file-end',
        'data-set-open-at-next-block',
    ],
)
def test_maud_names_the_broken_record_and_its_line(tmp_path, tail, line, message):
    source, before = _maud_source(tmp_path, tail)
    with pytest.raises(edi.IoError, match=re.escape(f':{before + line}: {message}')):
        _xray_bank().load_instrument_file(source)


@pytest.mark.parametrize('bank', ['1', '2'])
def test_maud_refuses_both_instruments_of_one_object(tmp_path, bank):
    # One object describes one instrument, so nothing says which of two devices owns its items.
    tail = '_diffrn_measurement_device second\n' + MAUD_END
    source, before = _maud_source(tmp_path, tail)
    message = f":{before + 1}: the object 'diffraction instrument' already holds an instrument"
    with pytest.raises((edi.IoError, ValueError, RuntimeError), match=re.escape(message)):
        _xray_bank().load_instrument_file(source, bank)


def test_maud_skips_the_tables_of_a_computed_custom_object(tmp_path):
    # MAUD saves computed tables in custom objects; their names are not the instrument's.
    tail = (
        '#custom_object_texture_factors\ndata_phase_1\n_diffrn_radiation_wavelength 9.9\n'
        '#end_custom_object_texture_factors\n'
    )
    source, _ = _maud_source(tmp_path, tail + MAUD_END)
    receiver = _xray_bank()
    receiver.load_instrument_file(source)
    assert receiver.instrument.setup_wavelength.value == 1.054, (
        'The wavelength must be the one the instrument itself gives.'
    )


def test_pdcif_calibration_loop_transfers_supplied_powers(tmp_path):
    source = tmp_path / 'powers.cif'
    fields = {
        tag: value
        for tag, value in witness.TOF_LAW.items()
        if tag not in {witness.TOF_ZERO, witness.DIFC, witness.QUADRATIC}
    }
    source.write_text(
        witness.cif_text(fields, {})
        + 'loop_\n_pd_calib_d_to_tof.power\n_pd_calib_d_to_tof.coeff\n'
        '0 17.25\n1 31654.25\n2 -0.75\n'
    )
    receiver = edi.ExperimentFactory.from_cif_str(
        HEADER + TOF + '_peak_profile.function tof_jorgensen\n'
    )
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
