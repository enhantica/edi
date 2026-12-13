"""End-to-end calibration and sample profiles against FullProf's calculated patterns."""

from __future__ import annotations

import json
import runpy
import shutil
from pathlib import Path

import edi
import numpy as np
import pytest

FIXTURES = Path(__file__).resolve().parents[2] / 'fixtures' / 'instrument_resolution'
REFERENCE = FIXTURES / 'fullprof'
ORACLE = json.loads((REFERENCE / 'oracle.json').read_text(encoding='utf-8'))
GENERATOR = runpy.run_path(str(FIXTURES / 'generate_fullprof_references.py'))
PHASE_WIDTHS = {
    'broad_gauss_size': 'size_gauss',
    'broad_gauss_strain': 'strain_gauss',
    'broad_lorentz_size': 'size_lorentz',
    'broad_lorentz_strain': 'strain_lorentz',
}


@pytest.mark.parametrize('case', ORACLE['cases'])
def test_fullprof_resolution_and_sample_match_direct_calculation(tmp_path, case):
    inputs = ORACLE['cases'][case]
    observed = tmp_path / 'case.dat'
    GENERATOR['write_observations'](observed, inputs['grid'])
    for filename, sha256 in inputs['inputs_sha256'].items():
        target = tmp_path / filename
        if target != observed:
            shutil.copyfile(REFERENCE / case / filename, target)
        assert GENERATOR['digest'](target) == sha256, (
            f'{case} must use the exact observations, PCR and instrument file supplied to fp2k.'
        )
    profiles = REFERENCE / 'profiles.npz'
    assert GENERATOR['digest'](profiles) == ORACLE['profiles_sha256'], (
        'The direct acceptance profile must match its recorded FullProf provenance.'
    )
    with np.load(profiles) as data:
        axis, expected = data[case]

    project = edi.Project.load(tmp_path / 'case.pcr')
    experiment = project.experiments[0]
    sample_parameters = inputs.get('sample_parameters', {})
    if sample_parameters:
        assert len(experiment.linked_structures) == 1, (
            f'{case} assigns the authored sample widths to exactly one phase.'
        )
        microstructure = experiment.microstructure[experiment.linked_structures[0].structure_id]
        for parameter, contribution in sample_parameters.items():
            assert getattr(microstructure, PHASE_WIDTHS[parameter]).value == contribution, (
                f'{case} must import the labelled {parameter} on its linked phase.'
            )
    values = np.full_like(axis, 100)
    sigma = np.full_like(axis, 10)
    if case.startswith('cw'):
        experiment.data = edi.PdCwlData(
            two_theta=axis, intensity_meas=values, intensity_meas_su=sigma
        )
    else:
        experiment.data = edi.PdTofData(
            time_of_flight=axis, intensity_meas=values, intensity_meas_su=sigma
        )
    project.calculate()
    actual = np.asarray(experiment.data.intensity_calc)
    assert actual.shape == expected.shape and np.isfinite(actual).all() and actual.max() > 0, (
        f'{case} must calculate a finite, nonempty pattern at every reference coordinate.'
    )
    scale = np.dot(actual, expected) / np.dot(actual, actual)
    residual = np.linalg.norm(scale * actual - expected) / np.linalg.norm(expected)
    print(f'{case}: relative L2 {residual:.6%}')
    assert residual <= 0.01, (
        f'{case} instrument and sample must agree with direct FullProf within 1% relative L2; '
        f'observed {residual:.6%}.'
    )
