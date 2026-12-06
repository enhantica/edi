"""Import the original GSAS-II model and compare its fixed-parameter calculation."""

from __future__ import annotations

import gzip
import hashlib
import json
from io import BytesIO
from pathlib import Path

import edi
import numpy as np
import pytest

FIXTURE = Path(__file__).resolve().parents[2] / 'fixtures' / 'sample_broadening' / 'gsas'
SIZE_MODELS = {
    'isotropic': 'isotropic',
    'uniaxial': 'uniaxial',
    'ellipsoidal': 'ellipsoid',
}
STRAIN_MODELS = {'isotropic': 'isotropic', 'generalized': 'stephens'}


@pytest.mark.parametrize('mode', ['cw', 'tof'])
@pytest.mark.parametrize('mixing', ['1', '0.5'])
@pytest.mark.parametrize(
    ('size', 'strain'),
    [
        ('isotropic', 'isotropic'),
        ('uniaxial', 'isotropic'),
        ('ellipsoidal', 'isotropic'),
        ('isotropic', 'generalized'),
        ('ellipsoidal', 'generalized'),
    ],
)
def test_gsas_sample_broadening_matches_source_pattern(tmp_path, mode, size, strain, mixing):
    case = f'{mode}-{size}-{strain}-{mixing}'
    manifest = json.loads((FIXTURE / 'gsas-reference.json').read_text(encoding='ascii'))
    evidence = next(profile for profile in manifest['profiles'] if profile['case'] == case)
    project_bytes = gzip.decompress((FIXTURE / f'{case}.gpx.gz').read_bytes())
    reference_bytes = gzip.decompress((FIXTURE / f'{case}.tsv.gz').read_bytes())
    assert hashlib.sha256(project_bytes).hexdigest() == evidence['gpx_sha256'], (
        'The imported GPX must preserve the project used by the independent pattern generator.'
    )
    assert hashlib.sha256(reference_bytes).hexdigest() == evidence['profile_sha256'], (
        'The reference profile must contain the pinned zero-cycle source calculation.'
    )
    reference_x, reference_y = np.loadtxt(BytesIO(reference_bytes), unpack=True)
    assert reference_x.size == evidence['points'] and np.linalg.norm(reference_y) > 0, (
        'The reference must cover the recorded grid and contain a nonzero powder signal.'
    )

    source = tmp_path / 'source.gpx'
    source.write_bytes(project_bytes)
    project = edi.Project.load(source)
    experiment = project.experiments[0]
    sample = experiment.microstructure[experiment.linked_structures[0].structure_id]
    assert sample.strain_model == STRAIN_MODELS[strain], (
        'Imported GSAS-II microstrain resides in the phase sample model.'
    )

    project.calculate()
    pattern = experiment.data
    np.testing.assert_allclose(
        pattern.axis(),
        reference_x,
        rtol=2e-8,
        atol=1e-8,
        err_msg='GSAS-II import retains the source instrument grid.',
    )
    candidate = np.asarray(pattern.intensity_calc)
    assert candidate.shape == reference_y.shape and np.isfinite(candidate).all(), (
        'Every point of the independent GSAS-II pattern is covered by the imported calculation.'
    )
    relative_l2 = np.linalg.norm(candidate - reference_y) / np.linalg.norm(reference_y)
    assert relative_l2 <= 0.01, (
        f'{case} must reproduce the GSAS-II forward pattern within 1% relative L2.'
    )
    assert sample.size_model == SIZE_MODELS[size], (
        f'GSAS-II {size} imports as the declared model {SIZE_MODELS[size]}.'
    )


@pytest.mark.parametrize(
    ('case', 'family'),
    [
        ('harmonic', 'size'),
        ('platelet', 'size'),
        ('needle', 'size'),
        ('quadratic', 'size'),
        ('quadratic_cross', 'size'),
        ('stephens', 'strain'),
    ],
)
def test_fullprof_sample_broadening_matches_source_pattern(tmp_path, case, family):
    base = FIXTURE.parent / 'fullprof'
    manifest = json.loads((base / 'fullprof-reference.json').read_text(encoding='ascii'))
    evidence = next(profile for profile in manifest if profile['case'] == case)
    observed = (
        FIXTURE.parents[3] / 'knowledge/verification/fullprof/pd-neut-cwl_pbso4_basic/pbso4.dat'
    ).read_bytes()
    control = (base / case / f'{case}.pcr').read_bytes()
    reference_bytes = gzip.decompress((base / case / 'reference.tsv.gz').read_bytes())
    assert hashlib.sha256(observed).hexdigest() == evidence['inputs']['pbso4.dat'], (
        'The FullProf control and importer use the same measured-data companion.'
    )
    assert hashlib.sha256(control).hexdigest() == evidence['inputs'][f'{case}.pcr'], (
        'The imported PCR must be the fixed-parameter PCR used by the reference calculation.'
    )
    assert hashlib.sha256(reference_bytes).hexdigest() == evidence['profile_sha256'], (
        'The reference profile must contain the pinned FullProf calculation.'
    )
    source = tmp_path / f'{case}.pcr'
    source.write_bytes(control)
    (tmp_path / 'pbso4.dat').write_bytes(observed)
    project = edi.Project.load(source)
    experiment = project.experiments[0]
    sample = experiment.microstructure[experiment.linked_structures[0].structure_id]
    model = {
        'platelet': 'uniaxial',
        'needle': 'uniaxial',
        'quadratic': 'ellipsoid',
        'quadratic_cross': 'ellipsoid',
    }.get(case, case)
    project.calculate()
    compare_fullprof_pattern(experiment.data, reference_bytes, case)
    assert getattr(sample, f'{family}_model') == model, (
        f'FullProf {case} imports as the declared model {model}.'
    )


def compare_fullprof_pattern(pattern, reference_bytes, case):
    reference_x, reference_y = np.loadtxt(BytesIO(reference_bytes), unpack=True)
    np.testing.assert_allclose(
        pattern.axis(),
        reference_x,
        rtol=0,
        atol=0.0005,
        err_msg='FullProf import preserves the fixed-parameter reference grid.',
    )
    actual = np.asarray(pattern.intensity_calc)
    included = (reference_x > 10.0) & (reference_x < 155.45)
    assert np.isfinite(actual[included]).all() and np.count_nonzero(included) > 2000, (
        'The comparison covers the included FullProf profile from both low and high angles.'
    )
    expected = reference_y[included]
    relative_l2 = np.linalg.norm(actual[included] - expected) / np.linalg.norm(expected)
    assert relative_l2 <= 0.01, (
        f'FullProf {case} must reproduce the source forward pattern within 1% relative L2.'
    )


def test_fullprof_tof_harmonics_and_stephens_match_source_pattern(tmp_path):
    name = 'lamn_pol_positive'
    base = FIXTURE.parent / 'fullprof'
    manifest = json.loads((base / 'fullprof-reference.json').read_text(encoding='ascii'))
    evidence = next(profile for profile in manifest if profile['case'] == name)
    inputs = {
        f'{name}.pcr': (base / name / f'{name}.pcr').read_bytes(),
        'respol.irf': (base / name / 'respol.irf').read_bytes(),
        'lamn_pol.dat': gzip.decompress((base / name / 'lamn_pol.dat.gz').read_bytes()),
    }
    assert {key: hashlib.sha256(value).hexdigest() for key, value in inputs.items()} == evidence[
        'inputs'
    ], 'The TOF import uses the same fixed inputs as the FullProf calculation.'
    polaris_rows = [line.split() for line in inputs['lamn_pol.dat'].splitlines() if line.strip()]
    assert all(len(row) == 5 and row[3:] == [b'1', b'0'] for row in polaris_rows), (
        'Every Polaris row contains X, Y, sigma and the same two unused control flags.'
    )
    observations = b''.join(b' '.join(row[:3]) + b'\n' for row in polaris_rows)
    for key, value in {**inputs, 'lamn_pol.dat': observations}.items():
        (tmp_path / key).write_bytes(value)
    project = edi.Project.load(tmp_path / f'{name}.pcr')
    experiment = project.experiments[0]
    sample = experiment.microstructure[experiment.linked_structures[0].structure_id]
    assert (sample.size_model, sample.strain_model) == ('harmonic', 'stephens'), (
        'LaMnO3 TOF import retains both anisotropic sample models.'
    )
    project.calculate()
    reference = gzip.decompress((base / name / 'reference.tsv.gz').read_bytes())
    assert hashlib.sha256(reference).hexdigest() == evidence['profile_sha256'], (
        'The TOF reference is the fixed-parameter FullProf calculation.'
    )
    _compare_fullprof_tof_pattern(experiment.data, reference, observations)


def _compare_fullprof_tof_pattern(pattern, reference, observations):
    x, y = np.loadtxt(BytesIO(reference), unpack=True)
    observed_x = np.loadtxt(BytesIO(observations), usecols=0)
    native_x = np.asarray(pattern.axis())
    # The PRF starts and ends at the control's calculation limits. Its
    # single-precision coordinates can differ by half a measured bin digit.
    tolerance = 0.0005 + 1e-10
    recorded = (observed_x >= x[0] - tolerance) & (observed_x <= x[-1] + tolerance)
    np.testing.assert_array_equal(
        native_x, observed_x[recorded], err_msg='FullProf TOF preserves the measured range.'
    )
    np.testing.assert_allclose(
        native_x,
        x,
        atol=tolerance,
        rtol=0,
        err_msg='Each calculated point matches its measured time to print precision.',
    )
    included = (x > 3000.0) & (x < 18700.0)
    actual = np.asarray(pattern.intensity_calc)[included]
    assert np.isfinite(actual).all() and np.count_nonzero(included) > 2000, (
        'The FullProf TOF comparison covers the included measured profile.'
    )
    expected = y[included]
    assert np.linalg.norm(actual - expected) / np.linalg.norm(expected) <= 0.01, (
        'LaMnO3 TOF matches the independent FullProf pattern within 1% relative L2.'
    )
