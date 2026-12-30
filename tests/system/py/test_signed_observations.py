"""Weighted recovery and observation admission from analytic neutron profiles."""

import math
import re
import warnings

import edi
import numpy as np
import pytest

from tests.fixtures.phase_factors.signed_observations import (
    POINT_COUNT,
    POWDER_WEIGHT_ROWS,
    ZERO_WEIGHT_OUTLIER,
    selected_rows,
    signed_pattern,
    write_project,
    write_weight_cif,
)


def project_for_route(parent, route, *, invalid=False):
    rows = selected_rows(invalid=invalid)
    tmp_path = write_project(parent, ('invalid-' if invalid else 'signed-') + route)
    project = edi.Project.load(tmp_path)
    if route == 'xye':
        source = tmp_path / 'pattern.xye'
        data = edi.ExperimentFactory.from_data_path(
            name='bank',
            data_path=source,
            sample_form='powder',
            beam_mode='constant wavelength',
            radiation_probe='neutron',
            scattering_type='bragg',
        ).data
    elif route == 'cif':
        source = tmp_path / 'pattern.cif'
        data = edi.ExperimentFactory.from_cif_path(source).data
    elif route == 'python':
        x, y, su = rows.T
        data = edi.PdCwlData(two_theta=x, intensity_meas=y, intensity_meas_su=su)
    else:
        return project
    project.experiments['bank'].data = data
    return project


def fit_count(project, result):
    report = edi.machine_report(project, result, edi.VerbosityEnum.COMPACT)
    line = re.search(r'(?m)^n_points_fitted=(\d+)$', report)
    assert line is not None, 'The machine fit result reports its used observation count'
    return int(line[1])


@pytest.mark.parametrize('route', ['xye', 'cif', 'project', 'scan', 'python'])
def test_weighted_fit_keeps_signed_observations(tmp_path, route):
    rows, reference_su = signed_pattern()
    assert np.count_nonzero(rows[:, 1] < 0) > POINT_COUNT / 10, (
        'The independent pattern includes a substantial measured negative population'
    )
    assert np.count_nonzero(rows[:, 1] == 0) > 10, (
        'Real zero observations with positive uncertainty occur away from the reflections'
    )
    project = project_for_route(tmp_path, route)
    result = project.analysis.fit()
    if route == 'scan':
        assert result.scan_outcome is not None, 'The scan runs the independently authored pattern'
        result = result.scan_outcome
    assert fit_count(project, result) == POINT_COUNT, (
        'All valid positive, zero and negative intensities enter the weighted fit'
    )
    for tail, truth, independent_su in zip(
        ('.scale', '.coef'), (0.5, 0.0), reference_su, strict=True
    ):
        parameters = [name for name in result.values if name.endswith(tail)]
        assert len(parameters) == 1, 'There is one fitted scale and one fitted background'
        name = parameters[0]
        su = result.uncertainty[name]
        assert 0.5 * independent_su < su < 2 * independent_su, (
            'The reported uncertainty follows the independent weighted normal equations'
        )
        assert abs(result.values[name] - truth) <= 3 * su, (
            'Scale and zero background recover the authored values within three uncertainties'
        )


@pytest.mark.parametrize('route', ['xye', 'cif', 'project', 'scan', 'python'])
def test_invalid_uncertainty_excludes_only_its_observation(tmp_path, route, capfd):
    with warnings.catch_warnings(record=True) as seen:
        warnings.simplefilter('always')
        project = project_for_route(tmp_path, route, invalid=True)
        result = project.analysis.fit()
    if route == 'scan':
        assert result.scan_outcome is not None, 'The scan admits the other authored observations'
        result = result.scan_outcome
    assert fit_count(project, result) == POINT_COUNT, (
        'The invalid-uncertainty point alone stays outside the weighted fit'
    )
    captured = capfd.readouterr()
    report = '\n'.join([*(str(item.message) for item in seen), captured.out, captured.err])
    assert re.search(
        r'(?im)^(?=.*(?:uncertaint|sigma|\bs\.u\.))(?=.*(?:exclud|omit|skip|unmeasur)).+', report
    ), 'The reader explains that the invalid uncertainty left an observation outside the fit'


def test_gaussian_width_limit_leaves_the_other_bank_at_its_minimum(tmp_path):
    tmp_path = write_project(tmp_path, 'width-limit')
    project = edi.Project.load(tmp_path)
    fit = project.analysis.fit()
    limited_bank = project.experiments['bank']
    other_bank = project.experiments['other']
    tangents = [math.tan(math.asin(1.54 / (2 * length))) for length in (4.1, 3.95)]
    bound = max(0.04 * t - 0.1 * t * t for t in tangents)
    width = limited_bank.instrument_profile.broad_gauss_w.value
    assert 0 <= width - bound <= 2e-6, (
        'The broad Lorentzian pushes the Gaussian variance to zero at an admitted reflection'
    )
    for actual, expected, tolerance in (
        (other_bank.instrument_profile.broad_gauss_w.value, 0.0025, 5e-6),
        (other_bank.linked_structures['phase'].scale.value, 0.5, 5e-4),
        (other_bank.background_terms[0].coef.value, 0.2, 5e-4),
    ):
        assert actual == pytest.approx(expected, abs=tolerance, rel=0), (
            'The independently identifiable bank reaches its analytic minimum despite the limit'
        )
    notes = '\n'.join((
        fit.stopping_rule,
        edi.machine_report(project, fit, edi.VerbosityEnum.FULL),
        *(warning.message for warning in fit.warnings),
    ))
    assert re.search(r'(?im)^(?=.*(?:peak width|gaussian|gauss))(?=.*(?:limit|bound)).+', notes), (
        'The fit result identifies the active peak-width limit'
    )


def test_processed_cif_weights_give_inverse_square_root_uncertainties(tmp_path):
    # IUCr pdCIF _pd_proc_ls_weight defines the inverse variance.
    source = write_weight_cif(tmp_path / 'weighted.cif')
    data = edi.ExperimentFactory.from_cif_path(source).data
    assert list(data.two_theta) == [row[0] for row in POWDER_WEIGHT_ROWS], (
        'Weighted processed CIF imports the complete two-theta grid'
    )
    assert list(data.intensity_meas) == [row[1] for row in POWDER_WEIGHT_ROWS], (
        'The weight column leaves the processed intensities intact'
    )
    expected = [1 / math.sqrt(weight) for _, _, weight, _ in POWDER_WEIGHT_ROWS]
    assert list(data.intensity_meas_su) == pytest.approx(expected, rel=1e-12), (
        'Positive least-squares weights give inverse square root standard uncertainties'
    )


def test_processed_cif_keeps_explicit_uncertainties_over_weights(tmp_path):
    source = write_weight_cif(tmp_path / 'weighted-with-su.cif', explicit_su=True)
    data = edi.ExperimentFactory.from_cif_path(source).data
    assert list(data.intensity_meas) == [row[1] for row in POWDER_WEIGHT_ROWS], (
        'Providing the explicit uncertainty column preserves the same measured intensities'
    )
    assert list(data.intensity_meas_su) == [row[3] for row in POWDER_WEIGHT_ROWS], (
        'The separately supplied standard uncertainties take precedence over positive weights'
    )


def _fit_weighted_cif(tmp_path, rows):
    source = write_weight_cif(tmp_path / 'weighted.cif', rows, explicit_su=True)
    root = write_project(tmp_path, 'cif-weight')
    project = edi.Project.load(root)
    project.experiments.remove('bank')
    project.experiments.add_from_cif_path(source)
    experiment = project.experiments[0]
    experiment.linked_structures.create(structure_id='phase', scale=0.0)
    experiment.background_type = 'polynomial'
    term = edi.PolynomialTerm()
    term.order = 0
    term.coef = 1.0
    term.coef.free = True
    experiment.background_terms = [term]
    fit = project.analysis.fit()
    return project, fit


def test_processed_cif_zero_weight_excludes_outlier_from_fit(tmp_path):
    base = tmp_path / 'control'
    base.mkdir()
    with_outlier = tmp_path / 'zero-weight'
    with_outlier.mkdir()
    project, control = _fit_weighted_cif(base, POWDER_WEIGHT_ROWS)
    changed, fit = _fit_weighted_cif(with_outlier, (*POWDER_WEIGHT_ROWS, ZERO_WEIGHT_OUTLIER))

    normalizer = sum(1 / su**2 for _, _, _, su in POWDER_WEIGHT_ROWS)
    mean = sum(y / su**2 for _, y, _, su in POWDER_WEIGHT_ROWS) / normalizer
    expected_chi = sum(((y - mean) / su) ** 2 for _, y, _, su in POWDER_WEIGHT_ROWS)
    expected_chi /= len(POWDER_WEIGHT_ROWS) - 1
    assert control.success and fit.success, (
        'Both processed CIF inputs complete their constant-background fit'
    )
    assert fit_count(project, control) == len(POWDER_WEIGHT_ROWS), (
        'Every positive-weight point enters the control fit'
    )
    assert project.experiments[0].background_terms[0].coef.value == pytest.approx(
        mean, abs=1e-6
    ), 'The control background matches the independent weighted solution'
    assert control.reduced_chi_square == pytest.approx(expected_chi, rel=1e-6), (
        'The control uses one free background term and all positive-weight residuals'
    )
    assert fit_count(changed, fit) == len(POWDER_WEIGHT_ROWS), (
        'A zero least-squares weight keeps only that observation out of the fit'
    )
    assert changed.experiments[0].background_terms[0].coef.value == pytest.approx(
        mean, abs=1e-6
    ), 'The zero-weight outlier cannot change the independent weighted background solution'
    assert fit.reduced_chi_square == pytest.approx(expected_chi, rel=1e-6), (
        'The excluded outlier contributes neither a residual nor a degree of freedom'
    )
