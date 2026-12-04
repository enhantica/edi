"""Resolution transfer across GSAS-II, native projects and saved instrument files."""

from __future__ import annotations

import hashlib
import json
import math
from pathlib import Path

import edi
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
    actual = _instrument_values(exported)
    assert actual.get('Type', '').strip() == instrument['Type'], (
        'The exported instrument must keep the original measurement mode.'
    )
    for key in TOF_KEYS if tof else CW_KEYS:
        assert key in actual, f'The export must preserve representable GSAS-II field {key}.'
        assert float(actual[key]) == pytest.approx(instrument[key], rel=2e-6, abs=1e-8), (
            f'Selected bank {oracle["bank"]} must round-trip GSAS-II field {key} '
            'in its file units.'
        )

    reopened = _experiment('reopened', tof=tof)
    reopened.load_instrument_file(exported)
    field = 'calib_d_to_tof_linear' if tof else 'setup_wavelength'
    assert getattr(reopened.instrument, field).value == pytest.approx(
        instrument['difC' if tof else 'Lam'], rel=2e-6
    ), 'Opening the export must restore the selected bank calibration.'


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
