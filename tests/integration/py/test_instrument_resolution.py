"""Resolution transfer across foreign instrument files and native experiments."""

from __future__ import annotations

import hashlib
import json
import logging
import math
import os
import shutil
import subprocess
import sys
from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

from tests.fixtures import instrument_cif_source as native
from tools.testing.fit_policy import FitPolicyViolation

FIXTURES = Path(__file__).resolve().parents[2] / 'fixtures' / 'instrument_resolution'
REFERENCE = json.loads((FIXTURES / 'gsas-reference.json').read_text(encoding='utf-8'))
CW_KEYS = ('Lam', 'Zero', 'U', 'V', 'W', 'X', 'Y', 'Z', 'SH/L')
TOF_KEYS = (
    '2-theta',
    'difC',
    'difA',
    'Zero',
    'alpha',
    'beta-0',
    'beta-1',
    'sig-0',
    'sig-1',
    'sig-2',
    'X',
    'Y',
    'Z',
)


def _experiment(name, *, tof):
    return edi.ExperimentFactory.from_scratch(
        name=name,
        beam_mode='time-of-flight' if tof else 'constant wavelength',
        radiation_probe='neutron',
        peak_type='tof_jorgensen_von_dreele' if tof else 'cwl_tch_pseudo_voigt_fcj',
    )


def _instrument_values(path):
    return dict(
        line.strip().split(':', 1)
        for line in path.read_text(encoding='utf-8').splitlines()
        if line.strip() and not line.startswith('#') and ':' in line
    )


@pytest.mark.parametrize('oracle', REFERENCE['profiles'], ids=['cw', 'tof-bank-1', 'tof-bank-2'])
def test_instprm_export_preserves_gsas_instrument_values(tmp_path, oracle):
    filename = oracle['input']
    instrument = oracle['instrument']
    source = FIXTURES / filename
    assert hashlib.sha256(source.read_bytes()).hexdigest() == oracle['input_sha256'], (
        'The imported instrument must be the same input GSAS-II read.'
    )
    tof = instrument['Type'] == 'PNT'
    experiment = _experiment('bank', tof=tof)
    experiment.load_instrument_file(str(source), bank=oracle['bank'] if tof else None)

    exported = tmp_path / 'instrument.instprm'
    experiment.save_instrument_file(str(exported))
    reopened = _experiment('reopened', tof=tof)
    reopened.load_instrument_file(str(exported))
    assert reopened.peak_profile.function == experiment.peak_profile.function, (
        'Standalone GSAS-II export must preserve the effective profile family on reread.'
    )
    reexported = tmp_path / 'reopened.instprm'
    reopened.save_instrument_file(str(reexported))

    for path in (exported, reexported):
        actual = _instrument_values(path)
        assert actual.get('Type', '').strip() == instrument['Type'], (
            'Each export must preserve the GSAS-II measurement mode through the reader.'
        )
        for key in TOF_KEYS if tof else CW_KEYS:
            assert key in actual, f'The export must preserve representable GSAS-II field {key}.'
            assert float(actual[key]) == pytest.approx(instrument[key], rel=2e-6, abs=1e-8), (
                f'Selected bank {oracle["bank"]} must round-trip GSAS-II field {key} '
                'in its file units.'
            )


def test_irf_export_preserves_fullprof_cw_calibration_through_the_reader(tmp_path):
    # FullProf Suite IRF_Files/LLB/3t2-si3n4.irf supplies the Res=1 control.
    # X and Z here are authored nonzero so dropping or interchanging a Lorentzian term is visible.
    source = tmp_path / '3t2-control.irf'
    source.write_text(
        """TITLE Authored Res=1 control based on FullProf 3t2-si3n4
! To be used with IRESO=1 in FullProf.2k
JOBT CW Neutrons
WAVE 1.225300 1.225300 0.0
PROF 7 0.0 0.0 0.0
CTHM 0.0
THRG 2.0 0.05 125.00
UVWXYZ 0.275264 -0.393932 0.216173 0.00317 0.01240 0.00419
""",
        encoding='utf-8',
    )
    expected = {
        'broad_gauss_u': 0.275264,
        'broad_gauss_v': -0.393932,
        'broad_gauss_w': 0.216173,
        'broad_lorentz_x': 0.00317,
        'broad_lorentz_y': 0.01240,
        'broad_lorentz_z': 0.00419,
    }
    bank = _experiment('standard', tof=False)
    bank.load_instrument_file(str(source))
    exported = tmp_path / 'calibrated.irf'
    bank.save_instrument_file(str(exported))
    reopened = _experiment('reopened', tof=False)
    reopened.load_instrument_file(str(exported))
    for experiment in (bank, reopened):
        assert experiment.experiment_type.radiation_probe == edi.RadiationProbeEnum.NEUTRON, (
            'Free-text FullProf JOBT must retain the explicitly stated neutron probe.'
        )
        assert experiment.instrument.setup_wavelength.value == pytest.approx(1.2253, rel=1e-7), (
            'FullProf Res=1 must preserve the independent neutron wavelength in angstroms.'
        )
        for field, value in expected.items():
            assert getattr(experiment.instrument_profile, field).value == pytest.approx(
                value, rel=1e-6
            ), f'The FullProf reader must recover the independent {field} on both reads.'


def test_native_reopen_keeps_loaded_calibration_fixed_and_editable(tmp_path):
    project = edi.Project(name='resolution')
    project.experiments.clear()
    project.structures.clear()
    project.structures.add_from_cif_path(FIXTURES / 'ceria.cif')
    project.experiments.add(_experiment('bank', tof=False))
    original = project.experiments['bank']
    original.linked_structures.create(structure_id=project.structures[0].name, scale=1.0)
    original.load_instrument_file(str(FIXTURES / 'gsas2_hb2a.instprm'))
    original.data = edi.PdCwlData(
        two_theta=np.linspace(25.0, 115.0, 91),
        intensity_meas=np.zeros(91),
        intensity_meas_su=np.ones(91),
    )
    target = tmp_path / 'native'
    project.save_as(target)
    saved = target / 'experiments/bank.edi'
    text = saved.read_text()
    assert '_instrument_file.locked' not in text, 'The writer must omit the retired lock tag.'
    document = gemmi.cif.read_string(text)
    document.sole_block().set_pair('_instrument_file.locked', 'yes')
    document.write_file(str(saved))
    reopened = edi.Project.load(target)
    experiment = reopened.experiments['bank']

    assert experiment.instrument_file == 'gsas2_hb2a.instprm', (
        'The native project must retain the loaded instrument basename after reopening.'
    )
    width = experiment.instrument_profile.broad_gauss_w
    assert width.value == pytest.approx(original.instrument_profile.broad_gauss_w.value), (
        'An older saved lock must leave the imported Gaussian width intact.'
    )
    assert width.free is False, 'The file Gaussian width must reopen fixed.'
    for column in ('two_theta', 'intensity_meas', 'intensity_meas_su'):
        assert np.array_equal(getattr(experiment.data, column), getattr(original.data, column)), (
            f'An older saved lock must preserve the measured {column}.'
        )
    experiment.instrument.calib_twotheta_offset.free = True
    assert experiment.instrument.calib_twotheta_offset.free is True, (
        'The receiving zero offset must remain editable.'
    )
    experiment.instrument_profile.broad_gauss_w.free = True
    assert experiment.instrument_profile.broad_gauss_w.free is True, (
        'A legacy project must let the loaded Gaussian width enter a fit directly.'
    )


def _gsas_array(oracle, filename, digest_key):
    archive = FIXTURES / f'{Path(oracle["input"]).stem}-bank{oracle["bank"]}'
    path = archive / filename
    assert hashlib.sha256(path.read_bytes()).hexdigest() == oracle[digest_key], (
        f'The GSAS-II fixture {filename} must match its recorded digest.'
    )
    return np.load(path, allow_pickle=False)


def _scaled_profile_error(profile, reference):
    # The two engines use different overall scale conventions for a simulated histogram.
    scale = np.dot(profile, reference) / np.dot(profile, profile)
    mismatch = np.linalg.norm(scale * profile - reference) / np.linalg.norm(reference)
    return scale, mismatch


def _calculate_gsas_profile(oracle, axis):
    tof = oracle['instrument']['Type'] == 'PNT'

    project = edi.Project(name='ceria')
    project.structures.clear()
    project.experiments.clear()
    project.structures.add_from_cif_path(FIXTURES / 'ceria.cif')
    project.experiments.add(_experiment('bank', tof=tof))
    experiment = project.experiments['bank']
    phase = project.structures[0].name
    experiment.linked_structures.create(structure_id=phase, scale=1.0)
    experiment.load_instrument_file(
        str(FIXTURES / oracle['input']), bank=oracle['bank'] if tof else None
    )
    size = oracle.get('size_um', REFERENCE['size_um'])
    strain = oracle.get('microstrain_ppm', REFERENCE['microstrain_ppm'])
    if tof:
        difc = oracle['instrument']['difC']
        experiment.microstructure.create(
            structure_id=phase,
            size_lorentz=1e-4 * difc / size,
            strain_lorentz=1e-6 * difc * strain,
        )
        data = edi.PdTofData(
            time_of_flight=axis,
            intensity_meas=np.zeros_like(axis),
            intensity_meas_su=np.ones_like(axis),
        )
    else:
        wavelength = oracle['instrument']['Lam']
        experiment.microstructure.create(
            structure_id=phase,
            size_lorentz=0.018 * wavelength / (math.pi * size),
            strain_lorentz=0.00018 * strain / math.pi,
        )
        data = edi.PdCwlData(
            two_theta=axis,
            intensity_meas=np.zeros_like(axis),
            intensity_meas_su=np.ones_like(axis),
        )
    experiment.data = data
    project.calculate()

    profile = np.asarray(experiment.data.intensity_calc)
    assert profile.shape == axis.shape, (
        'The calculated powder pattern must cover the independent GSAS-II axis.'
    )
    assert np.isfinite(profile).all() and np.count_nonzero(profile) > 40, (
        'The generated profile must contain finite intensities from resolved ceria peaks.'
    )
    return profile


@pytest.mark.parametrize(
    'oracle',
    REFERENCE['profiles'] + REFERENCE['direct_profiles'],
    ids=['cw', 'tof-bank-1', 'tof-bank-2', 'direct-cw-instprm', 'direct-tof-prm'],
)
def test_instrument_plus_sample_matches_gsas_forward_profile(oracle):
    axis = _gsas_array(oracle, 'x.npy', 'x_sha256')
    profile = _calculate_gsas_profile(oracle, axis)
    if 'kernel_control_sha256' in oracle:
        reference_file, digest_key = 'kernel-control.npy', 'kernel_control_sha256'
    else:
        reference_file, digest_key = 'ycalc.npy', 'ycalc_sha256'
    reference = _gsas_array(oracle, reference_file, digest_key)
    scale, mismatch = _scaled_profile_error(profile, reference)
    logging.getLogger(__name__).info('%s relative L2 %.6f%%', reference_file, 100 * mismatch)
    assert scale > 0 and mismatch < 0.01, (
        'Instrument plus sample must reproduce the independent GSAS-II reference within '
        f'1% relative L2 after one global scale factor. {oracle["input"]} bank {oracle["bank"]} '
        f'differs from {reference_file} by {mismatch:.4%}.'
    )


@pytest.mark.parametrize(
    ('oracle', 'recorded'),
    zip(REFERENCE['profiles'], (0.0359, 0.0494, 0.0347), strict=True),
    ids=['hb2a-fcj-quadrature', 'hrpd1-tof-rise-sign', 'hrpd2-tof-rise-sign-and-edge'],
)
def test_raw_gsas_profile_defect_regression_pin(oracle, recorded):
    # Regression values from the raw-ycalc replay, measured against this Edi implementation.
    axis = _gsas_array(oracle, 'x.npy', 'x_sha256')
    raw = _gsas_array(oracle, 'ycalc.npy', 'ycalc_sha256')
    _, mismatch = _scaled_profile_error(_calculate_gsas_profile(oracle, axis), raw)
    logging.getLogger(__name__).info('Raw GSAS-II defect residual %.6f%%', 100 * mismatch)
    # Allow one unit of the last reported digit in percentage points.
    assert mismatch == pytest.approx(recorded, abs=0.0001), (
        f'The raw GSAS-II defect residual must retain its regression value of {recorded:.2%}.'
    )


def test_hrpd_bank_2_keeps_tail_from_below_measured_range():
    oracle = REFERENCE['profiles'][2]
    instrument = oracle['instrument']
    axis = _gsas_array(oracle, 'x.npy', 'x_sha256')
    reference = _gsas_array(oracle, 'kernel-control.npy', 'kernel_control_sha256')

    # The cubic ceria cell and the published HRPD bank calibration locate (664).
    d_spacing = 5.411858 / math.sqrt(6**2 + 6**2 + 4**2)
    centre = (
        instrument['Zero'] + instrument['difC'] * d_spacing + instrument['difA'] * d_spacing**2
    )
    assert centre == pytest.approx(19986.682, abs=0.001) and centre < axis[0], (
        'The ceria (664) reflection must be centred just below the first measured TOF bin.'
    )

    profile = _calculate_gsas_profile(oracle, axis)
    # The first 200 microseconds cover the visible (664) wing before the next centre.
    # Fit the single global scale on the remaining bins so the wing cannot set its own amplitude.
    edge = axis < axis[0] + 200
    scale, _ = _scaled_profile_error(profile[~edge], reference[~edge])
    mismatch = np.linalg.norm(scale * profile[edge] - reference[edge]) / np.linalg.norm(
        reference[edge]
    )
    logging.getLogger(__name__).info(
        'HRPD bank 2 (664) at %.3f μs, first %d bins relative L2 %.6f%%',
        centre,
        np.count_nonzero(edge),
        100 * mismatch,
    )
    assert scale > 0 and mismatch < 0.01, (
        'The reflection below the HRPD bank 2 measured range must contribute its first 200 μs '
        f'of visible tail within 1% relative L2 of the padded reference. Observed {mismatch:.4%}.'
    )


def _save_experiment_block(experiment, directory):
    project = edi.Project(name='experiment_round_trip')
    project.experiments.clear()
    if experiment.linked_structures:
        project.structures.add_from_cif_str(native.PHASE)
    project.experiments.add(experiment)
    project.save_as(directory)
    source = directory / 'experiments' / f'{experiment.name}.edi'
    return gemmi.cif.read_file(str(source)).sole_block()


_NATIVE_STANDARD = (
    'data_standard\n'
    '_edi.schema_version 6\n'
    '_experiment_type.sample_form powder\n'
    '_experiment_type.scattering_type bragg\n'
    '_peak_profile.cutoff_widths 12\n'
    '_experiment_type.radiation_probe neutron\n'
)


@pytest.mark.parametrize('tof', [False, True], ids=['cw-table', 'tof-table'])
def test_native_instrument_round_trip_preserves_every_table_knot(tmp_path, tof):
    if tof:
        columns = (
            'd_spacing',
            'broad_gauss_variance',
            'broad_lorentz_fwhm',
            'rise_alpha',
            'decay_beta',
            'centre_shift',
        )
        expected = (
            (
                0.641238746291,
                26.301973691724,
                12.723974691123,
                0.341871296451,
                0.207123739164,
                -0.051234764192,
            ),
            (
                1.245789134691,
                41.712359135846,
                17.124678194336,
                0.273417419331,
                0.151251762936,
                0.271564271842,
            ),
        )
        setup = (
            "_experiment_type.beam_mode 'time-of-flight'\n"
            '_peak_profile.function tof_jorgensen_von_dreele\n'
            '_instrument.calib_d_to_tof_linear 48235.19\n'
            '_instrument.calib_d_to_tof_offset 8\n'
            '_instrument.calib_d_to_tof_quadratic 1.72\n'
            '_instrument.setup_twotheta_bank 168.33\n'
            '_instrument_profile.broad_gauss_sigma_0 25\n'
            '_instrument_profile.broad_gauss_sigma_1 221.2\n'
            '_instrument_profile.broad_gauss_sigma_2 0\n'
            '_instrument_profile.broad_lorentz_gamma_0 4\n'
            '_instrument_profile.broad_lorentz_gamma_1 0\n'
            '_instrument_profile.broad_lorentz_gamma_2 0\n'
            '_instrument_profile.rise_alpha_0 0\n'
            '_instrument_profile.rise_alpha_1 0.1272\n'
            '_instrument_profile.decay_beta_0 0.025998\n'
            '_instrument_profile.decay_beta_1 0.007945\n'
        )
    else:
        columns = ('two_theta', 'broad_gauss_fwhm', 'broad_lorentz_fwhm', 'centre_shift')
        expected = (
            (40.107349547128, 0.127341547333, 0.021158147516, -0.056124971268),
            (120.603481297394, 0.191842578112, 0.057234471921, 0.011701429388),
        )
        setup = (
            "_experiment_type.beam_mode 'constant wavelength'\n"
            '_peak_profile.function cwl_tch_pseudo_voigt_fcj\n'
            '_instrument_profile.asym_fcj_sl 0\n'
            '_instrument_profile.asym_fcj_dl 0\n'
            '_instrument.setup_wavelength 1.54056\n'
            '_instrument.calib_twotheta_offset 0\n'
            '_instrument_profile.broad_gauss_u 0\n'
            '_instrument_profile.broad_gauss_v 0\n'
            '_instrument_profile.broad_gauss_w 0.007\n'
            '_instrument_profile.broad_lorentz_x 0\n'
            '_instrument_profile.broad_lorentz_y 0.025\n'
        )
    authored = tmp_path / 'standard.edi'
    authored.write_text(
        _NATIVE_STANDARD
        + setup
        + 'loop_\n_linked_structure.structure_id\n_linked_structure.scale\nphase 1\n'
        'loop_\n_microstructure.structure_id\n_microstructure.size_model\n'
        '_microstructure.strain_model\n_microstructure.size_gauss\n'
        'phase isotropic none 0.125\n'
        + '_instrument_profile.kind table\nloop_\n'
        + ''.join(f'_instrument_profile_table.{column}\n' for column in columns)
        + ''.join(' '.join(map(str, row)) + '\n' for row in expected),
        encoding='utf-8',
    )

    # Nontrivial decimal knots, rate/width conventions, and signed shifts specified above.
    def check_table(block):
        assert gemmi.cif.as_string(block.find_value('_instrument_profile.kind')) == 'table', (
            'The selected table representation must survive an experiment save.'
        )
        actual = block.find('_instrument_profile_table.', list(columns))
        assert tuple(tuple(float(cell) for cell in row) for row in actual) == expected, (
            'Every calibration knot and signed shift must survive exactly.'
        )

    experiment = edi.ExperimentFactory.from_cif_path(authored)
    block = _save_experiment_block(experiment, tmp_path / 'native')
    check_table(block)
    assert [
        (phase, float(value))
        for phase, value in block.find('_microstructure.', ['structure_id', 'size_gauss'])
    ] == [('phase', 0.125)], 'Loading a native experiment must also bring its sample profile.'

    cif = tmp_path / 'calibration.cif'
    cif.write_text(authored.read_text(encoding='utf-8'), encoding='utf-8')
    receiver = _experiment('other_sample', tof=tof)
    receiver.linked_structures.create(structure_id='phase', scale=1.0)
    receiver.microstructure.create(structure_id='phase', size_gauss=0.375)
    receiver.load_instrument_file(str(cif))
    assert receiver.microstructure['phase'].size_gauss.value == 0.375, (
        'The foreign CIF instrument selector must leave the receiving sample width intact.'
    )
    assert receiver.instrument_file == cif.name, (
        'A CIF instrument block must retain its foreign source basename.'
    )
    check_table(_save_experiment_block(receiver, tmp_path / 'foreign'))


def test_native_instrument_round_trip_keeps_independent_cw_laws(tmp_path):
    # The same U, V, W have different meanings in degrees and tan(theta).
    # Persist the selected bases and the coefficients at project save precision.
    expected = {
        '_instrument_profile.broad_gauss_u': 0.000002134695143769,
        '_instrument_profile.broad_gauss_v': -0.000137239374527,
        '_instrument_profile.broad_gauss_w': 0.024783452930823,
        '_instrument_profile.broad_lorentz_x': 0.012341591726841,
        '_instrument_profile.broad_lorentz_y': 0.032541349883619,
        '_instrument_profile.broad_lorentz_z': 0.005194138736212,
    }
    source = tmp_path / 'standard.edi'
    source.write_text(
        _NATIVE_STANDARD + "_experiment_type.beam_mode 'constant wavelength'\n"
        '_instrument.setup_wavelength 1.54056\n'
        '_instrument.calib_twotheta_offset 0\n'
        '_peak_profile.function cwl_tch_pseudo_voigt_fcj\n'
        '_instrument_profile.broad_gauss_law two_theta\n'
        '_instrument_profile.broad_lorentz_law tan_theta\n'
        + ''.join(f'{tag} {value}\n' for tag, value in expected.items()),
        encoding='utf-8',
    )
    experiment = edi.ExperimentFactory.from_cif_path(source)
    block = _save_experiment_block(experiment, tmp_path / 'reopened')
    law = gemmi.cif.as_string(block.find_value('_instrument_profile.broad_gauss_law'))
    assert law == 'two_theta', (
        'Saving the loaded native experiment must preserve the non-default Gaussian angular basis.'
    )
    lorentz = block.find_value('_instrument_profile.broad_lorentz_law')
    assert not lorentz or gemmi.cif.as_string(lorentz) == 'tan_theta', (
        'The Lorentzian basis must remain independently tan when Gaussian uses two theta.'
    )
    # Crysta ADR-0092 §7 specifies six significant digits for values without an s.u.
    saved = {
        '_instrument_profile.broad_gauss_u': 0.00000213470,
        '_instrument_profile.broad_gauss_v': -0.000137239,
        '_instrument_profile.broad_gauss_w': 0.0247835,
        '_instrument_profile.broad_lorentz_x': 0.0123416,
        '_instrument_profile.broad_lorentz_y': 0.0325413,
        '_instrument_profile.broad_lorentz_z': 0.00519414,
    }
    assert {tag: float(block.find_value(tag)) for tag in saved} == saved, (
        'Native CW must preserve all six coefficients at documented save precision.'
    )


def test_native_instrument_round_trip_keeps_the_tof_crossover_law(tmp_path):
    # FullProf Res=6 (S21) doubles as an independent inventory of the two branches.
    # The native representation stores the rise and decay times rather than their reciprocals.
    expected = {
        '_instrument.calib_d_to_tof_linear': 7478.332,
        '_instrument.calib_d_to_tof_offset': 0.125,
        '_instrument.calib_d_to_tof_thermal_offset': -0.371948213569,
        '_instrument.calib_d_to_tof_thermal_linear': 7459.7754,
        '_instrument.calib_d_to_tof_thermal_reciprocal': 19.9522,
        '_instrument.calib_crossover_position': 1.264,
        '_instrument.calib_crossover_width': 2.363,
        '_instrument_profile.rise_time_epithermal_0': 1.4705,
        '_instrument_profile.decay_time_epithermal_0': 2.483,
        '_instrument_profile.rise_time_epithermal_1': -0.8533,
        '_instrument_profile.decay_time_epithermal_1': 9.298,
        '_instrument_profile.rise_time_thermal_0': 7.387,
        '_instrument_profile.decay_time_thermal_0': 27.18,
        '_instrument_profile.rise_time_thermal_1': 4.0124,
        '_instrument_profile.decay_time_thermal_1': 4.733,
    }
    source = tmp_path / 'standard.edi'
    source.write_text(
        _NATIVE_STANDARD + "_experiment_type.beam_mode 'time-of-flight'\n"
        '_instrument.setup_twotheta_bank 144.845\n'
        '_instrument.calib_d_to_tof_law crossover\n'
        '_instrument.calib_d_to_tof_quadratic 0\n'
        '_peak_profile.function tof_jorgensen_von_dreele\n'
        '_instrument_profile.rise_alpha_0 0\n'
        '_instrument_profile.rise_alpha_1 0\n'
        '_instrument_profile.decay_beta_0 0\n'
        '_instrument_profile.decay_beta_1 0\n'
        '_instrument_profile.broad_gauss_sigma_0 3.5544\n'
        '_instrument_profile.broad_gauss_sigma_1 33.0419\n'
        '_instrument_profile.broad_gauss_sigma_2 0\n'
        '_instrument_profile.broad_lorentz_gamma_0 0\n'
        '_instrument_profile.broad_lorentz_gamma_1 0\n'
        '_instrument_profile.broad_lorentz_gamma_2 0\n'
        + ''.join(f'{tag} {value}\n' for tag, value in expected.items()),
        encoding='utf-8',
    )
    experiment = edi.ExperimentFactory.from_cif_path(source)
    block = _save_experiment_block(experiment, tmp_path / 'reopened')
    assert (
        gemmi.cif.as_string(block.find_value('_instrument.calib_d_to_tof_law')) == 'crossover'
    ), 'The saved experiment must keep the thermal and epithermal crossover selector.'
    saved = {
        **expected,
        '_instrument.calib_d_to_tof_linear': 7478.33,
        '_instrument.calib_d_to_tof_thermal_offset': -0.371948,
        '_instrument.calib_d_to_tof_thermal_linear': 7459.78,
    }
    assert {tag: float(block.find_value(tag)) for tag in saved} == saved, (
        'Native TOF must retain both crossover branches at documented save precision.'
    )


def _analytic_gaussian_project(name, fwhm):
    standard_cell = """data_phase
_edi.schema_version 3
_space_group.name_h_m 'P 1'
_cell.length_a 1
_cell.length_b 0.60
_cell.length_c 0.55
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
Si Si a Biso 0 0 0 1 0
"""
    # Bragg: d(100)=1 A and lambda=1 A gives 2theta=60 degrees. Add the
    # instrument zero. The Gaussian FWHM fits against the analytic half-height.
    amplitude = 250.0
    offset = 0.125
    native_axis = np.linspace(58.8, 61.2, 241)

    project = edi.Project(name=name)
    project.experiments.clear()
    project.structures.clear()
    project.structures.add_from_cif_str(standard_cell)
    experiment = edi.ExperimentFactory.from_scratch(
        name='bank',
        beam_mode='constant wavelength',
        radiation_probe='neutron',
        peak_type='cwl_gaussian',
    )
    project.experiments.add(experiment)
    bank = project.experiments['bank']
    bank.linked_structures.create(structure_id='phase', scale=0.01)
    bank.linked_structures[0].scale.free = True
    bank.instrument.setup_wavelength.value = 1.0
    bank.instrument.calib_twotheta_offset.value = offset
    bank.instrument_profile.broad_gauss_u.value = 0.0
    bank.instrument_profile.broad_gauss_v.value = 0.0
    bank.instrument_profile.broad_gauss_w.value = 0.035
    delta = (native_axis - (60 + offset)) / fwhm
    bank.data = edi.PdCwlData(
        two_theta=native_axis,
        intensity_meas=amplitude * np.exp(-4 * np.log(2) * delta**2),
        intensity_meas_su=np.ones_like(native_axis),
    )
    return project


def test_cli_sample_fit_keeps_the_native_standard_calibration(tmp_path):
    def instrument_parameters(bank):
        return (
            bank.instrument.setup_wavelength,
            bank.instrument_profile.broad_gauss_u,
            bank.instrument_profile.broad_gauss_v,
            bank.instrument_profile.broad_gauss_w,
        )

    def instrument_values(bank):
        return (
            bank.instrument.calib_twotheta_offset.value,
            *(parameter.value for parameter in instrument_parameters(bank)),
        )

    standard = _analytic_gaussian_project('standard', 0.2)
    calibration = standard.experiments['bank']
    # The analytic standard has FWHM 0.2 degrees, so its Gaussian W is 0.04 degrees².
    calibration.instrument_profile.broad_gauss_w.value = 0.04
    fitted = instrument_values(calibration)
    standard_path = tmp_path / 'standard'
    standard.save_as(standard_path)

    command = [sys.executable, '-m', 'edi', 'fit']
    with pytest.raises(FitPolicyViolation, match='does not resolve to a corpus case'):
        subprocess.run([*command, str(standard_path)], timeout=30, check=False)
    _check_cli_ceria_fit(tmp_path, command)

    sample = _analytic_gaussian_project('sample', 0.3)
    measured = sample.experiments['bank'].data
    replacement = edi.PdCwlData(
        two_theta=np.array(measured.two_theta, copy=True),
        intensity_meas=np.array(measured.intensity_meas, copy=True),
        intensity_meas_su=np.array(measured.intensity_meas_su, copy=True),
    )
    block = gemmi.cif.read_file(str(standard_path / 'experiments' / 'bank.edi')).sole_block()
    (observations,) = (
        item
        for item in block
        if item.loop is not None and '_data.intensity_meas' in item.loop.tags
    )
    observations.erase()
    sample.experiments.clear()
    sample.experiments.add(edi.ExperimentFactory.from_cif_str(block.as_string()))
    target = sample.experiments['bank']
    assert instrument_values(target) == fitted, (
        'The unmeasured experiment must retain the fitted instrument.'
    )
    target.data = replacement
    for field in ('two_theta', 'intensity_meas', 'intensity_meas_su'):
        assert np.array_equal(getattr(target.data, field), getattr(replacement, field)), (
            f'First observation loading must install the sample values for {field}.'
        )
    assert instrument_values(target) == fitted, (
        'Loading the first observations must keep every fitted instrument value.'
    )
    parameters = instrument_parameters(target)
    for parameter in parameters:
        parameter.free = False
    offset = target.instrument.calib_twotheta_offset
    offset.free = True
    assert all(not parameter.free for parameter in parameters), (
        'The native instrument wavelength and widths can be fixed individually.'
    )
    assert offset.free is True and offset.value == fitted[0], (
        'I7 keeps the measurement zero offset fittable at its transported value.'
    )
    assert target.instrument_file is None, (
        'Fixing the native calibration must require no instrument file.'
    )
    for parameter in parameters:
        parameter.free = True
    assert all(parameter.free for parameter in parameters), (
        'Each fixed calibration parameter can return directly to the fit selection.'
    )


def _check_cli_ceria_fit(tmp_path, command):
    case = tmp_path / 'lemans'
    shutil.copytree(
        FIXTURES.parents[2] / 'docs/user/cli/pd-xray-cwl_ceo2-round-robin_sample/project',
        case,
    )
    before = edi.Project.load(case)
    template = before.experiments['sample']

    def calibration(bank):
        return (
            bank.instrument.setup_wavelength.value,
            bank.instrument_profile.broad_gauss_u.value,
            bank.instrument_profile.broad_gauss_v.value,
            bank.instrument_profile.broad_gauss_w.value,
            bank.instrument_profile.broad_lorentz_x.value,
            bank.instrument_profile.broad_lorentz_y.value,
            bank.instrument_profile.broad_lorentz_z.value,
        )

    completed = subprocess.run(
        [*command, str(case), '--report', 'machine'],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
        env={**os.environ, 'OMP_NUM_THREADS': '1'},
    )
    assert completed.returncode == 0, (
        f'The sample with fixed calibration must fit through the CLI: {completed.stderr}'
    )
    replayed = edi.Project.load(case)
    finished = replayed.experiments['sample']
    assert calibration(finished) == calibration(template), (
        'The persisted Le Mans sample fit must keep the standard widths and wavelength.'
    )
    assert (
        all(
            not getattr(finished.instrument_profile, term).free
            for term in (
                'broad_gauss_u',
                'broad_gauss_v',
                'broad_gauss_w',
                'broad_lorentz_x',
                'broad_lorentz_y',
                'broad_lorentz_z',
            )
            if getattr(finished.instrument_profile, term) is not None
        )
        and not finished.instrument.setup_wavelength.free
    ), 'The persisted sample fit must keep the imported standard parameters fixed.'
    assert finished.instrument_file == template.instrument_file, (
        'The sample fit must preserve the imported standard provenance.'
    )
    for column in ('two_theta', 'intensity_meas', 'intensity_meas_su'):
        assert np.array_equal(getattr(finished.data, column), getattr(template.data, column)), (
            f'The sample fit must preserve the measured {column}.'
        )
    # Balzar et al. (2004), Eq. 18 and Table 4 give 224 Å for Le Mans with standard strain.
    lorentz = math.pi / 2 * finished.microstructure['broadened'].size_lorentz.value
    gauss = (
        math.sqrt(finished.microstructure['broadened'].size_gauss.value)
        / 2
        * math.sqrt(math.pi / math.log(2))
    )
    ratio = lorentz / (math.sqrt(math.pi) * gauss)
    breadth = gauss * math.exp(-(ratio**2)) / math.erfc(ratio)
    size = finished.instrument.setup_wavelength.value / math.radians(breadth)
    assert size == pytest.approx(224, rel=0.05), (
        'The fixed-calibration Le Mans fit must recover the published volume-weighted size.'
    )
