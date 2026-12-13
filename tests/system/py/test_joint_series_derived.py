"""Independent covariance and written uncertainties at every fitted series point."""

import shutil

import edi as engine
import numpy as np
import pytest

from tests.fixtures.joint_series import cases, oracle
from tests.integration.py.test_relation_derived_values import moment_project

SCALES = (('zeta', 'phase'), ('zeta', 'other'), ('alpha', 'phase'))
MOMENTS = ('modulus', 'polar', 'azimuthal')


@pytest.fixture(scope='module')
def fitted_points(tmp_path_factory):
    tmp_path = tmp_path_factory.mktemp('derived-points')
    moment_project(tmp_path / 'template')
    root = cases.derived_series(tmp_path / 'template', tmp_path / 'series', engine)
    fitted = []
    # Each prefix returns the unrounded terminal fit while the model retains the
    # template (EDI ADR-0116 point 12). Earlier CSV rows also exercise carry-over.
    for count, key in enumerate(cases.POINTS, 1):
        run = tmp_path / f'prefix-{count}'
        shutil.copytree(root, run)
        for later in cases.POINTS[count:]:
            for file in (run / 'scan').glob(later + '_*'):
                file.unlink()
        template = engine.Project.load(run)
        before = [parameter.value for parameter in template.free_parameters]
        result = template.analysis.fit()
        assert [parameter.value for parameter in template.free_parameters] == before, (
            'Fitting the series leaves its template values available for a new scan'
        )
        _, points = cases.csv_rows(run / 'analysis/results.csv')
        _, banks = cases.csv_rows(run / 'analysis/results_experiments.csv')
        assert [row['point'] for row in points] == list(cases.POINTS[:count]), (
            'Every prefix must retain its own point rows in declared order'
        )
        model, selected = fitted_point(run, tmp_path / f'point-{count}', banks, key)
        row = points[-1]
        oracle.outcome(row)
        values, covariance = fitted_covariance(model, result)
        fitted.append((model, row, selected, values, covariance))
    return fitted


@pytest.mark.parametrize('channel', [*MOMENTS, 'fraction', 'follower'])
def test_derived_series_columns_follow_each_point_covariance(fitted_points, channel):
    errors = [
        check_moments(model, row, values, covariance, channel)
        if channel in MOMENTS
        else check_ratios(model, selected, values, covariance, channel)
        for model, row, selected, values, covariance in fitted_points
    ]
    assert len(set(errors)) == 3, (
        'Magnitude, both angles, fraction and follower must each have varying errors'
    )


def fitted_point(run, destination, banks, key):
    selected = {row['experiment']: row for row in banks if row['point'] == key}
    assert set(selected) == set(cases.BANKS), 'Every fitted point reports both measured bank files'
    shutil.copytree(
        run,
        destination,
        ignore=shutil.ignore_patterns('scan', 'results.csv', 'results_experiments.csv'),
    )
    analysis = destination / 'analysis/analysis.edi'
    text = analysis.read_text().split('_sequential_fit.data_dir', 1)[0]
    analysis.write_text(text.replace('_fitting_mode.type sequential', '_fitting_mode.type joint'))
    cases.embed_point(
        destination, {bank: run / row['file_path'] for bank, row in selected.items()}
    )
    return engine.Project.load(destination), selected


def moment_values(a):
    return cases.spherical([1.2 * a, -0.7 + 0.2 * (a - 4.1), 2.3, a, 6.2, 7.3, 90, 100.5, 90])


def fitted_covariance(model, result):
    named_parameters = {
        'structures[phase].cell.length_a': model.structures['phase'].cell.length_a,
        **{
            f'experiments[{bank}].linked_structures[{phase}].scale': model
            .experiments[bank]
            .linked_structures[phase]
            .scale
            for bank, phase in SCALES
        },
    }
    assert set(result.values) == set(named_parameters) == set(result.uncertainty), (
        'The terminal point must return the shared cell and three fitted scales with their errors'
    )
    for name, parameter in named_parameters.items():
        parameter.value = result.values[name]
    values = np.array([result.values[name] for name in named_parameters])
    covariance, _ = cases.calculation_covariance(model, list(named_parameters.values()))
    np.testing.assert_allclose(
        [result.uncertainty[name] for name in named_parameters],
        np.sqrt(np.diag(covariance)),
        rtol=0.03,
        err_msg='The terminal fit must retain its own independent-column covariance',
    )
    return values, covariance


def check_moments(model, row, values, covariance, channel):
    expected = moment_values(values[0])
    step = 1e-5 * values[0]
    derivative = (moment_values(values[0] + step) - moment_values(values[0] - step)) / (2 * step)
    moment_errors = np.abs(derivative) * np.sqrt(covariance[0, 0])
    assert all(error > 0 for error in moment_errors), (
        'The fitted series direction must give nonzero errors to both angles and magnitude'
    )
    index = MOMENTS.index(channel)
    view = model.structures['phase'].atom_site_moment['A'].spherical
    value = getattr(view, 'azimuth' if channel == 'azimuthal' else channel).value
    assert value == pytest.approx(expected[index], rel=1e-9, abs=1e-9), (
        'The fitted point must follow the closed-form oblique-cell conversion'
    )
    oracle.series_cells(
        row, 'phase.atom_site_moment.A.spherical_' + channel, expected[index], moment_errors[index]
    )
    return moment_errors[index]


def check_ratios(model, selected, values, covariance, channel):
    _, u, v, t = values
    if channel == 'fraction':
        gradient = np.array([0, -v, u, 0]) / (u + v) ** 2
        sigma = float(np.sqrt(gradient @ covariance @ gradient))
        expected = v / (u + v)
        for bank in cases.BANKS:
            value = model.experiments[bank].linked_structures['other'].weight_fraction.value
            assert value == pytest.approx(expected, rel=1e-10), (
                'Equal-ZMV constrained banks must share the independent Hill-Howard fraction'
            )
            oracle.series_cells(
                selected[bank], 'linked_structure.other.weight_fraction', expected, sigma
            )
        return sigma
    gradient = np.array([0, -t * v / u**2, t / u, v / u])
    sigma = float(np.sqrt(gradient @ covariance @ gradient))
    follower = model.experiments['alpha'].linked_structures['other'].scale
    expected = t * v / u
    assert follower.value == pytest.approx(expected, rel=1e-10), (
        'The follower value must compose the leader ratio and member scale'
    )
    oracle.series_cells(selected['alpha'], 'linked_structure.other.scale', expected, sigma)
    return sigma
