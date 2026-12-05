"""Resolution transfer across GSAS-II, native projects and saved instrument files."""

from __future__ import annotations

import hashlib
import json
import math
import os
import subprocess
import sys
from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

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
        peak_type='tof-jorgensen-von-dreele' if tof else 'cwl-tch-pseudo-voigt-fcj',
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
    experiment.load_instrument_file(source, bank=oracle['bank'])

    exported = tmp_path / 'instrument.instprm'
    experiment.save_instrument_file(exported)
    reopened = _experiment('reopened', tof=tof)
    reopened.load_instrument_file(exported)
    reexported = tmp_path / 'reopened.instprm'
    reopened.save_instrument_file(reexported)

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
    bank.load_instrument_file(source)
    exported = tmp_path / 'calibrated.irf'
    bank.save_instrument_file(exported)
    reopened = _experiment('reopened', tof=False)
    reopened.load_instrument_file(exported)
    for experiment in (bank, reopened):
        assert experiment.instrument.setup_wavelength.value == pytest.approx(1.2253, rel=1e-7), (
            'FullProf Res=1 must preserve the independent neutron wavelength in angstroms.'
        )
        for field, value in expected.items():
            assert getattr(experiment.peak, field).value == pytest.approx(value, rel=1e-6), (
                f'The FullProf reader must recover the independent {field} on both reads.'
            )


def test_native_reopen_keeps_the_loaded_instrument_locked_until_unlock(tmp_path):
    project = edi.Project(name='resolution')
    project.experiments.clear()
    project.experiments.add(_experiment('bank', tof=False))
    original = project.experiments['bank']
    original.load_instrument_file(FIXTURES / 'gsas2_hb2a.instprm')
    target = tmp_path / 'native'
    project.save_as(target)
    reopened = edi.Project.load(target)
    experiment = reopened.experiments['bank']

    assert experiment.instrument_file == 'gsas2_hb2a.instprm', (
        'The native project must retain the loaded instrument basename after reopening.'
    )
    assert experiment.instrument_locked is True, (
        'The saved instrument must reopen in the locked state.'
    )
    with pytest.raises((ValueError, RuntimeError), match=r'(?i)lock'):
        experiment.peak.broad_gauss_w.free = True
    assert experiment.peak.broad_gauss_w.free is False, (
        'A refused fit edit must leave the file Gaussian width fixed.'
    )
    experiment.instrument.calib_twotheta_offset.free = True
    assert experiment.instrument.calib_twotheta_offset.free is True, (
        'The zero offset must remain editable while the instrument file is locked.'
    )
    experiment.instrument_locked = False
    experiment.peak.broad_gauss_w.free = True
    assert experiment.peak.broad_gauss_w.free is True, (
        'Explicit unlock must permit the loaded Gaussian width to enter a fit.'
    )


def _profile_arrays(oracle):
    filename = oracle['input']
    archive = FIXTURES / f'{Path(filename).stem}-bank{oracle["bank"]}'
    x_path, y_path = archive / 'x.npy', archive / 'ycalc.npy'
    for path, key in [(x_path, 'x_sha256'), (y_path, 'ycalc_sha256')]:
        assert hashlib.sha256(path.read_bytes()).hexdigest() == oracle[key], (
            f'The reference array {path.name} must be the output recorded by the GSAS-II pin.'
        )
    axis = np.load(x_path, allow_pickle=False)
    reference = np.load(y_path, allow_pickle=False)
    return axis, reference


@pytest.mark.parametrize('oracle', REFERENCE['profiles'], ids=['cw', 'tof-bank-1', 'tof-bank-2'])
def test_instrument_plus_sample_matches_gsas_forward_profile(oracle):
    axis, reference = _profile_arrays(oracle)
    tof = oracle['instrument']['Type'] == 'PNT'

    project = edi.Project(name='ceria')
    project.structures.clear()
    project.experiments.clear()
    project.structures.add_from_cif_path(FIXTURES / 'ceria.cif')
    project.experiments.add(_experiment('bank', tof=tof))
    experiment = project.experiments['bank']
    experiment.linked_structures.create(structure_id=project.structures[0].name, scale=1.0)
    experiment.load_instrument_file(FIXTURES / oracle['input'], bank=oracle['bank'])
    size, strain = REFERENCE['size_um'], REFERENCE['microstrain_ppm']
    if tof:
        difc = oracle['instrument']['difC']
        experiment.peak.broad_lorentz_size.value = 1e-4 * difc / size
        experiment.peak.broad_lorentz_strain.value = 1e-6 * difc * strain
        data = edi.PdTofData(
            time_of_flight=axis,
            intensity_meas=np.zeros_like(axis),
            intensity_meas_su=np.ones_like(axis),
        )
    else:
        wavelength = oracle['instrument']['Lam']
        experiment.peak.broad_lorentz_size.value = 0.018 * wavelength / (math.pi * size)
        experiment.peak.broad_lorentz_strain.value = 0.00018 * strain / math.pi
        data = edi.PdCwlData(
            two_theta=axis,
            intensity_meas=np.zeros_like(axis),
            intensity_meas_su=np.ones_like(axis),
        )
    experiment.data = data
    project.calculate()

    profile = np.asarray(experiment.data.intensity_calc)
    assert profile.shape == reference.shape == axis.shape, (
        'The calculated powder pattern must cover the independent GSAS-II axis.'
    )
    assert np.isfinite(profile).all() and np.count_nonzero(profile) > 40, (
        'The generated profile must contain finite intensities from resolved ceria peaks.'
    )
    # The two engines use different overall scale conventions for a simulated histogram.
    scale = np.dot(profile, reference) / np.dot(profile, profile)
    mismatch = np.linalg.norm(scale * profile - reference) / np.linalg.norm(reference)
    assert scale > 0 and mismatch < 0.01, (
        f'Instrument plus sample must reproduce the GSAS-II profile within 1% relative L2 '
        f'after one global scale factor; observed {mismatch:.4%}.'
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
            '_peak.type tof-jorgensen-von-dreele\n'
            '_instrument.calib_d_to_tof_linear 48235.19\n'
            '_instrument.setup_twotheta_bank 168.33\n'
        )
    else:
        columns = ('two_theta', 'broad_gauss_fwhm', 'broad_lorentz_fwhm', 'centre_shift')
        expected = (
            (40.107349547128, 0.127341547333, 0.021158147516, -0.056124971268),
            (120.603481297394, 0.191842578112, 0.057234471921, 0.011701429388),
        )
        setup = (
            "_experiment_type.beam_mode 'constant wavelength'\n"
            '_peak.type cwl-tch-pseudo-voigt-fcj\n'
            '_instrument.setup_wavelength 1.54056\n'
        )
    authored = tmp_path / 'authored.instrument.cif'
    authored.write_text(
        'data_standard\n_experiment_type.radiation_probe neutron\n'
        + setup
        + '_peak.resolution_kind table\nloop_\n'
        + ''.join(f'_peak_table.{column}\n' for column in columns)
        + ''.join(' '.join(map(str, row)) + '\n' for row in expected),
        encoding='utf-8',
    )
    # Nontrivial decimal knots, rate/width conventions, and signed shifts specified
    # directly above. There is no engine-produced golden.
    experiment = _experiment('standard', tof=tof)
    experiment.load_instrument_file(authored)
    experiment.peak.broad_gauss_size.value = 0.125
    experiment.peak.broad_lorentz_strain.value = 0.25
    exported = tmp_path / 'calibrated.instrument.cif'
    experiment.save_instrument_file(exported)
    document = gemmi.cif.read_file(str(exported))
    block = document.sole_block()
    assert gemmi.cif.as_string(block.find_value('_peak.resolution_kind')) == 'table', (
        'Native export must preserve the selected table representation.'
    )
    actual = block.find('_peak_table.', list(columns))
    assert tuple(tuple(float(cell) for cell in row) for row in actual) == expected, (
        'Every calibration knot and signed shift must round-trip without numeric truncation.'
    )
    for sample_item in ('broad_gauss_size', 'broad_lorentz_strain'):
        assert not block.find_value(f'_peak.{sample_item}'), (
            'A nonzero sample width must be absent from the instrument-only export.'
        )
    reopened = _experiment('other_sample', tof=tof)
    reopened.peak.broad_gauss_size.value = 0.375
    reopened.load_instrument_file(exported)
    assert reopened.instrument_file == exported.name and reopened.instrument_locked, (
        'Opening the exported table must restore its file provenance and lock.'
    )
    assert reopened.peak.broad_gauss_size.value == 0.375, (
        'Applying table resolution must leave the receiving sample width intact.'
    )
    second = tmp_path / 'second.instrument.cif'
    reopened.save_instrument_file(second)
    reopened_document = gemmi.cif.read_file(str(second))
    replayed = reopened_document.sole_block().find('_peak_table.', list(columns))
    assert tuple(tuple(float(cell) for cell in row) for row in replayed) == expected, (
        'The exported table must survive loading into a different experiment and another save.'
    )


def test_native_instrument_round_trip_keeps_independent_cw_laws(tmp_path):
    # The same U, V, W have different meanings in degrees and tan(theta).
    # Persist the selected basis as well as the exact numbers at both angles.
    expected = {
        '_peak.broad_gauss_u': 0.000002134695143769,
        '_peak.broad_gauss_v': -0.000137239374527,
        '_peak.broad_gauss_w': 0.024783452930823,
        '_peak.broad_lorentz_x': 0.012341591726841,
        '_peak.broad_lorentz_y': 0.032541349883619,
        '_peak.broad_lorentz_z': 0.005194138736212,
    }
    source = tmp_path / 'calibration.instrument.cif'
    source.write_text(
        'data_standard\n'
        '_experiment_type.radiation_probe neutron\n'
        "_experiment_type.beam_mode 'constant wavelength'\n"
        '_instrument.setup_wavelength 1.54056\n'
        '_peak.type cwl-tch-pseudo-voigt-fcj\n'
        '_peak.gauss_law two_theta\n'
        '_peak.lorentz_law tan\n' + ''.join(f'{tag} {value}\n' for tag, value in expected.items()),
        encoding='utf-8',
    )
    experiment = _experiment('standard', tof=False)
    experiment.load_instrument_file(source)
    exported = tmp_path / 'calibrated.instrument.cif'
    experiment.save_instrument_file(exported)
    document = gemmi.cif.read_file(str(exported))
    block = document.sole_block()
    law = gemmi.cif.as_string(block.find_value('_peak.gauss_law'))
    assert law == 'two_theta', (
        'Native export must preserve the non-default Gaussian angular basis.'
    )
    lorentz = block.find_value('_peak.lorentz_law')
    assert not lorentz or gemmi.cif.as_string(lorentz) == 'tan', (
        'The Lorentzian basis must remain independently tan when Gaussian uses two theta.'
    )
    assert {tag: float(block.find_value(tag)) for tag in expected} == expected, (
        'The instrument file must preserve each coefficient exactly alongside its law.'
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
        '_peak.rise_epithermal_0': 1.4705,
        '_peak.decay_epithermal_0': 2.483,
        '_peak.rise_epithermal_1': -0.8533,
        '_peak.decay_epithermal_1': 9.298,
        '_peak.rise_thermal_0': 7.387,
        '_peak.decay_thermal_0': 27.18,
        '_peak.rise_thermal_1': 4.0124,
        '_peak.decay_thermal_1': 4.733,
    }
    source = tmp_path / 'crossover.instrument.cif'
    source.write_text(
        'data_standard\n'
        '_experiment_type.radiation_probe neutron\n'
        "_experiment_type.beam_mode 'time-of-flight'\n"
        '_instrument.setup_twotheta_bank 144.845\n'
        '_instrument.calib_d_to_tof_law crossover\n'
        '_peak.type tof-jorgensen-von-dreele\n'
        '_peak.broad_gauss_sigma_0 3.5544\n'
        '_peak.broad_gauss_sigma_1 33.0419\n'
        '_peak.broad_gauss_sigma_2 0\n'
        + ''.join(f'{tag} {value}\n' for tag, value in expected.items()),
        encoding='utf-8',
    )
    experiment = _experiment('standard', tof=True)
    experiment.load_instrument_file(source)
    exported = tmp_path / 'calibrated.instrument.cif'
    experiment.save_instrument_file(exported)
    document = gemmi.cif.read_file(str(exported))
    block = document.sole_block()
    assert (
        gemmi.cif.as_string(block.find_value('_instrument.calib_d_to_tof_law')) == 'crossover'
    ), 'Native export must preserve the thermal and epithermal crossover selector.'
    assert {tag: float(block.find_value(tag)) for tag in expected} == expected, (
        'The two zero offsets, crossover data and both sets of time coefficients must be exact.'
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
        peak_type='cwl-gaussian',
    )
    project.experiments.add(experiment)
    bank = project.experiments['bank']
    bank.linked_structures.create(structure_id='phase', scale=0.01)
    bank.linked_structures[0].scale.free = True
    bank.instrument.setup_wavelength.value = 1.0
    bank.instrument.calib_twotheta_offset.value = offset
    bank.peak.broad_gauss_u.value = 0.0
    bank.peak.broad_gauss_v.value = 0.0
    bank.peak.broad_gauss_w.value = 0.035
    delta = (native_axis - (60 + offset)) / fwhm
    bank.data = edi.PdCwlData(
        two_theta=native_axis,
        intensity_meas=amplitude * np.exp(-4 * np.log(2) * delta**2),
        intensity_meas_su=np.ones_like(native_axis),
    )
    return project


def test_cli_sample_fit_keeps_the_native_standard_calibration(tmp_path):
    def instrument_values(project):
        bank = project.experiments['bank']
        return (
            bank.instrument.setup_wavelength.value,
            bank.instrument.calib_twotheta_offset.value,
            bank.peak.broad_gauss_u.value,
            bank.peak.broad_gauss_v.value,
            bank.peak.broad_gauss_w.value,
        )

    standard = _analytic_gaussian_project('standard', 0.2)
    calibration = standard.experiments['bank']
    calibration.peak.broad_gauss_w.free = True
    fit = standard.analysis.fit()
    assert fit.converged and calibration.peak.broad_gauss_w.value == pytest.approx(
        0.04, rel=0.005
    ), 'The analytic sharp line must calibrate the width on a specimen with no sample broadening.'
    fitted = instrument_values(standard)
    filename = tmp_path / 'calibrated.instrument.cif'
    calibration.save_instrument_file(filename)

    # Composition adds size_g / cos²(theta) to Gaussian FWHM². At theta=30,
    # H_G=0.30 and instrumental H_G=0.20 give size_g=0.0375.
    sample = _analytic_gaussian_project('sample', 0.3)
    target = sample.experiments['bank']
    target.load_instrument_file(filename)
    assert instrument_values(sample) == fitted, (
        'The fitted law coefficients and zero must round-trip through the native calibration file.'
    )
    target.peak.broad_gauss_size.value = 0.01
    target.peak.broad_gauss_size.free = True
    for owned in (target.instrument.calib_twotheta_offset, target.peak.broad_gauss_w):
        with pytest.raises((ValueError, RuntimeError), match=r'(?i)lock'):
            owned.free = True
    path = tmp_path / 'sample'
    sample.save_as(path)
    completed = subprocess.run(
        [sys.executable, '-m', 'edi', 'fit', str(path), '--report', 'machine'],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
        env={**os.environ, 'OMP_NUM_THREADS': '1'},
    )
    assert completed.returncode == 0, (
        f'The locked sample must fit through the CLI: {completed.stderr}'
    )
    replayed = edi.Project.load(path)
    finished = replayed.experiments['bank']
    assert finished.instrument_locked and instrument_values(replayed) == fitted, (
        'The persisted CLI fit must leave the entire fitted instrument unchanged and locked.'
    )
    assert finished.peak.broad_gauss_size.value == pytest.approx(0.0375, rel=0.005), (
        'Only the sample width must recover the independent increase in Gaussian variance.'
    )
    finished.instrument_locked = False
    finished.instrument.calib_twotheta_offset.free = True
    finished.peak.broad_gauss_w.free = True
    assert finished.instrument.calib_twotheta_offset.free and finished.peak.broad_gauss_w.free, (
        'Unlock must restore both the calibrated position and width to the fit selection.'
    )
