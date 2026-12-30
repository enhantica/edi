"""independent background traces, declared dispatch and linear invariants.

FullProf owns the .bac values; NumPy's documented polynomial definitions own
basis/derivative values. No correctness value comes from the engine under test.
"""

from __future__ import annotations

import hashlib
import json
import runpy
from pathlib import Path

import edi as engine
import numpy as np
import pytest

from conftest import corpus_case_dir
from tests.fixtures.project_save.reference import six_digits

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = ROOT / 'tests/fixtures/c13_t6_background'
REFERENCE = json.loads((FIXTURE / 'reference.json').read_text())
CASES = tuple(REFERENCE['cases'])
MATERIALIZE = runpy.run_path(str(FIXTURE / 'project.py'))['materialize']


def _trace(case):
    row = REFERENCE['cases'][case]
    x, y = np.loadtxt(FIXTURE / (case + '.bac'), comments='!').T
    # Ppl=2 writes the axis minus Zero; the polynomial uses the observed axis.
    return row, x + row['zero'], y


def basis(row, x):
    count = len(row['coefficients'])
    if row['type'] == 'chebyshev':
        z = (2 * x - row['x_min'] - row['x_max']) / (row['x_max'] - row['x_min'])
        return np.polynomial.chebyshev.chebvander(z, count - 1)
    return np.polynomial.polynomial.polyvander(x / row['origin'] - 1, count - 1)


def load_project(tmp_path, row, x, observed=None, **kwargs):
    if observed is None:
        observed = np.zeros_like(x)
    return engine.Project.load(MATERIALIZE(tmp_path, row, x, observed, **kwargs))


def _background(project):
    project.analysis.calculate()
    return np.asarray(project.experiment.data.intensity_bkg).copy()


@pytest.mark.parametrize('case', CASES)
def test_independent_trace_and_closed_form_control(case):
    row, x, expected = _trace(case)
    for filename, digest in row['sha256'].items():
        assert hashlib.sha256((FIXTURE / filename).read_bytes()).hexdigest() == digest, (
            ' independent FullProf artifacts must retain their authoring hashes'
        )
    actual = basis(row, x) @ np.asarray(row['coefficients'])
    assert np.max(np.abs(actual - expected)) < row['bac_tolerance'], (
        ' the FullProf trace must match its independently evaluated background definition '
        'within the declared single-precision and printed-coordinate allowance'
    )


@pytest.mark.parametrize('case', CASES)
def test_declared_kernel_matches_every_fullprof_background_point(tmp_path, case):
    row, x, expected = _trace(case)
    project = load_project(tmp_path / 'input', row, x)
    actual = _background(project)
    assert actual.shape == expected.shape, (
        ' background calculation must retain every independent FullProf coordinate'
    )
    assert np.isfinite(actual).all(), ' each background value must remain finite'
    assert np.max(np.abs(actual - expected)) < row['bac_tolerance'], (
        ' declared Chebyshev/plain polynomial dispatch must match the FullProf Ppl=2 trace '
        'over the whole pattern, including nontrivial origin/range normalization'
    )


@pytest.mark.parametrize('case', CASES)
def test_line_segment_prior_art_remains_declared_and_distinct(tmp_path, case):
    row, x, _ = _trace(case)
    x = x[:: max(1, len(x) // 41)]
    project = load_project(tmp_path / 'line', row, x, kind='line-segment')
    expected = 10 + 25 * (x - x[0]) / (x[-1] - x[0])
    assert np.allclose(_background(project), expected, rtol=0, atol=1e-10), (
        ' the original declared line-segment kernel must retain linear interpolation'
    )
    polynomial = load_project(tmp_path / 'polynomial', row, x)
    assert not np.allclose(_background(polynomial), expected, rtol=0, atol=1), (
        ' switching the background declaration on the same structural/instrument model '
        'must select a different calculation'
    )


@pytest.mark.parametrize('case', CASES)
def test_nonconstant_zero_intercept_does_not_select_line_segment(tmp_path, case):
    row, _, _ = _trace(case)
    x = np.linspace(row['x_min'], row['x_max'], 43)
    coefficients = np.zeros(len(row['coefficients']))
    coefficients[1] = 17.3
    project = load_project(tmp_path, row, x, coefficients=coefficients)
    assert np.allclose(_background(project), basis(row, x) @ coefficients, rtol=0, atol=1e-10), (
        ' a zero intercept must retain the declared nonconstant model'
    )


@pytest.mark.parametrize('case', CASES)
def test_background_declaration_values_and_free_flags_survive_two_saves(tmp_path, case):
    row, _, _ = _trace(case)
    x = np.linspace(row['x_min'], row['x_max'], 43)
    coefficients = np.asarray(row['coefficients']) + np.arange(len(row['coefficients'])) / 10
    selected = [0, len(coefficients) // 2, len(coefficients) - 1]
    project = load_project(tmp_path / 'input', row, x, coefficients=coefficients, free=selected)
    expected = basis(row, x) @ coefficients
    np.testing.assert_allclose(
        _background(project),
        expected,
        rtol=0,
        atol=1e-8,
        err_msg='Before Save the declared background consumes the exact authored coefficients',
    )
    coefficients = np.asarray([six_digits(value) for value in coefficients])
    expected = basis(row, x) @ coefficients
    for generation in range(2):
        destination = tmp_path / f'save-{generation}'
        project.save_as(destination)
        project = engine.Project.load(destination)
        assert len(project.free_parameters) == len(selected), (
            ' both saves must preserve the mixed fixed/free coefficient set'
        )
        actual_free = np.asarray([parameter.value for parameter in project.free_parameters])
        assert np.allclose(actual_free, coefficients[selected], rtol=0, atol=1e-10), (
            'Both saves retain free coefficient identities and independently rounded values'
        )
        assert np.allclose(_background(project), expected, rtol=0, atol=1e-8), (
            'Saved background uses independently rounded coefficients '
            'with exact type and normalization'
        )


@pytest.mark.parametrize('case', CASES)
def test_public_fit_recovers_all_coefficients_from_independentbasis(case):
    row, _, _ = _trace(case)
    x = np.linspace(row['x_min'], row['x_max'], 71)
    target = np.asarray(row['coefficients'])
    observed = basis(row, x) @ target
    # Same independent coefficient target/start/free set, now a manifest-declared corpus case.
    source = corpus_case_dir('background-' + case) / 'project'
    # The runtime policy supplies a session-private corpus copy. Public fit does not save.
    project = engine.Project.load(source)
    assert np.allclose(project.experiment.data.intensity_meas, observed, rtol=0, atol=1e-10), (
        ' the corpus must retain the same independent closed-form observations'
    )
    start = np.asarray([parameter.value for parameter in project.free_parameters])
    assert np.allclose(start, target + np.linspace(0.1, 0.7, len(target)), rtol=0, atol=1e-10), (
        ' every corpus coefficient must start displaced from its independent target'
    )
    assert len(project.free_parameters) == len(target), (
        ' a coefficient-only fit must include every coefficient, including zero high orders'
    )
    project._minimizer_chi_square_tolerance = project._minimizer_chi_square_tolerance or 1e-6
    project._minimizer_max_iterations = project._minimizer_max_iterations or 50
    project.analysis.fit()
    actual = np.asarray([parameter.value for parameter in project.free_parameters])
    assert np.allclose(actual, target, rtol=0, atol=2e-5), (
        ' the public fit with its linear seed and polish must recover every coefficient '
        'from independent closed-form observations'
    )
    assert np.allclose(_background(project), observed, rtol=0, atol=2e-5), (
        ' the fitted background must consume the recovered model-owned coefficients'
    )


def _load_and_calculate(directory):
    project = engine.Project.load(directory)
    project.analysis.calculate()


@pytest.mark.parametrize(
    'damage', ['missing-type', 'unknown-type', 'zero-origin', 'nan-coef', 'duplicate-order']
)
def test_invalid_polynomial_declarations_refuse_before_calculation(tmp_path, damage):
    row, _, _ = _trace('pearl')
    x = np.linspace(row['x_min'], row['x_max'], 31)
    directory = MATERIALIZE(tmp_path, row, x, np.zeros_like(x))
    file = directory / 'experiments/experiment.edi'
    text = file.read_text()
    replacement = {
        'missing-type': ('_background.type polynomial\n', ''),
        'unknown-type': ('_background.type polynomial', '_background.type unsupported-polynomial'),
        'zero-origin': ('_background.origin 7000', '_background.origin 0'),
        'nan-coef': ('0 2181.025', '0 nan'),
        'duplicate-order': ('1 221.414', '0 221.414'),
    }
    old, new = replacement[damage]
    assert old in text, ' each malformed-input witness must reach the named declaration'
    file.write_text(text.replace(old, new, 1))
    with pytest.raises((ValueError, RuntimeError)):
        _load_and_calculate(directory)


_RANGE_GRID = np.arange(10.0, 100.0, 10.0)
_RANGE_BASIS = {
    'project': 'pd-neut-cwl_background_range',
    'origin': 37.0,
    'x_min': 26.0,
    'x_max': 64.0,
    'coefficients': [40.0, -3.0, 2.0],
}


def _range_constants(experiment):
    return experiment.background_origin, experiment.background_x_min, experiment.background_x_max


@pytest.mark.parametrize('kind', ['chebyshev', 'polynomial'])
@pytest.mark.parametrize(
    ('regions', 'unmeasured', 'ends'),
    [
        pytest.param([(5, 25), (65, 95)], [], (30, 60), id='excluded-ends'),
        pytest.param([(5, 15), (85, 95)], [20, 30, 80], (40, 70), id='unusable-uncertainty'),
        pytest.param([(5, 35), (55, 95)], [], (40, 50), id='exactly-two'),
        pytest.param([(5, 35), (45, 95)], [], (10, 90), id='one-point-fallback'),
        pytest.param([(5, 95)], [], (10, 90), id='no-point-fallback'),
    ],
)
def test_a_new_background_uses_the_retained_points_for_its_basis(
    tmp_path, kind, regions, unmeasured, ends
):
    x = _RANGE_GRID
    sigma = np.where(np.isin(x, unmeasured), 0.0, 1.0)
    project = load_project(
        tmp_path, {**_RANGE_BASIS, 'uncertainties': sigma}, x, 20 + x / 10, kind='line-segment'
    )
    experiment = project.experiment
    assert list(experiment.data.axis()) == list(x), (
        'The complete authored axis must reach the selector'
    )
    assert list(experiment.data.intensity_meas_su) == list(sigma), (
        'The supplied zero uncertainties must remain unusable measured points'
    )
    experiment.excluded_regions = regions
    experiment.background.type = kind

    low, high = ends
    expected = (None, low, high) if kind == 'chebyshev' else ((low + high) / 2, None, None)
    assert _range_constants(experiment) == expected, (
        'The new series uses the first and last eligible points, or the full axis below two points'
    )


@pytest.mark.parametrize('kind', ['chebyshev', 'polynomial'])
def test_a_saved_background_keeps_its_declared_curve_when_regions_change(tmp_path, kind):
    row = {**_RANGE_BASIS, 'type': kind}
    x = _RANGE_GRID
    folder = MATERIALIZE(tmp_path / 'old', row, x, 20 + x / 10)
    path = folder / 'experiments/experiment.edi'
    with path.open('a') as f:
        f.write(
            '\nloop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
            '1 5 35\n2 75 95\n'
        )
    project = engine.Project.load(folder)
    experiment = project.experiment
    expected = basis(row, x) @ row['coefficients']
    constants = (
        (None, row['x_min'], row['x_max']) if kind == 'chebyshev' else (row['origin'], None, None)
    )
    assert _range_constants(experiment) == constants, (
        'Opening an existing project keeps its saved basis even with excluded ends'
    )
    before = (x > 35) & (x < 75)
    np.testing.assert_allclose(
        _background(project),
        np.where(before, expected, np.nan),
        rtol=0,
        atol=1e-9,
        err_msg='An existing project evaluates its saved series on the original included points',
    )
    experiment.excluded_regions = [(45, 65)]
    after = (x < 45) | (x > 65)
    np.testing.assert_allclose(
        _background(project),
        np.where(after, expected, np.nan),
        rtol=0,
        atol=1e-9,
        err_msg='A later exclusion preserves the curve even at re-included points',
    )
    assert _range_constants(experiment) == constants, (
        'Changing the fit mask leaves the declared basis of the existing coefficients'
    )
    assert [term.coef.value for term in experiment.background_terms] == row['coefficients'], (
        'Changing the fit mask leaves every existing coefficient in its original basis'
    )
