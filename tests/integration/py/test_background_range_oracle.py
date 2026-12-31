# SPDX-License-Identifier: BSD-3-Clause
"""Automatic background range checks against analytic, noisy powder patterns."""

import re
import warnings

import edi
import numpy as np
import pytest
from numpy.polynomial import chebyshev, polynomial

from tests.fixtures.background_estimate.project import materialize

PROFILES = ('constant', 'line', 'hump', 'tof-fiftyfold', 'near-zero', 'milliscale', 'negative')
RANGES = [1.0, 2.0, 5.0, 0.5]
# Release 27.1 regression ceilings, rounded up to absorb fraction-of-a-count
# evaluation differences across builds.
GAP_27_1 = {'polynomial': (5.215, 5.609), 'chebyshev': (10.754, 15.662)}


def observations(profile):
    # The physical axis is deliberately far from [0, 1]. The hump is a single smooth
    # feature in the background, and no crystallographic scale is enabled in the project.
    t = np.linspace(0, 1, 321)
    x = 62 + 20 * t
    noise = 0.35
    if profile == 'constant':
        truth = np.full_like(t, 75.0)
    elif profile == 'line':
        truth = 55 + 40 * t
    elif profile == 'tof-fiftyfold':
        x = 50000 + 40000 * t
        truth = 1 + 49 * (1 - t)
        noise = 0.12
    elif profile == 'near-zero':
        truth = 1e-7 * (-0.55 + 0.9 * t + 0.05 * t**2)
        noise = 1e-9
    elif profile == 'negative':
        truth = -60 + 18 * t
    else:
        truth = 60 + 35 * t + 24 * (4 * t * (1 - t)) ** 2
        if profile == 'symmetric':
            x = -4 + 8 * t
        if profile == 'milliscale':
            truth *= 0.001
            noise *= 0.001
    # Fixed independent bounded draws avoid imposing a periodic signal on the background.
    jitter = np.random.default_rng(268).uniform(-noise, noise, len(t))
    return x, truth, jitter, noise


def basis(experiment):
    if experiment.background_type == 'chebyshev':
        return experiment.background_x_min, experiment.background_x_max
    return (experiment.background_origin,)


def configure(tmp_path, profile, kind, stretch, *, gap, cap=None, calculate=True):
    x, truth, noise_samples, noise = observations(profile)
    tmp_path.mkdir(parents=True, exist_ok=True)
    source = tmp_path / 'measurement.xye'
    # Unequal positive s.u. values avoid the separate placeholder-error heuristic.
    su = noise * (1 + 0.05 * np.cos(np.arange(len(x))))
    np.savetxt(source, np.column_stack((x, truth + noise_samples, su)), fmt='%.17g')
    excluded = [(x[110], x[210])] if gap else []
    path = materialize(
        tmp_path / 'experiment',
        {
            'input_file': source,
            'beam_mode': 'time-of-flight' if profile == 'tof-fiftyfold' else 'constant wavelength',
            'active_endpoints': (x[0], x[-1]),
            'excluded': excluded,
        },
        kind=kind,
    )
    project = edi.Project.load(path)
    experiment = project.experiment
    if profile == 'symmetric':
        # The corrected diffraction angle stays physical while the background axis is signed.
        experiment.instrument.calib_twotheta_offset.value = -8
    low, high = x[0], x[0] + stretch * (x[-1] - x[0])
    # Polynomial stores the origin rather than two domain endpoints. Type the
    # midpoint of the same hypothetical range as the Chebyshev version uses.
    if kind == 'chebyshev':
        typed = (low, high)
        experiment.background_x_min, experiment.background_x_max = typed
    else:
        typed = ((low + high) / 2,)
        experiment.background_origin = typed[0]
    assert basis(experiment) == typed, 'The fixture sets the authored background basis'
    experiment.background_estimate.max_terms = cap
    experiment.background_estimate.method = 'arpls'
    experiment.background_estimate.width = 6
    experiment.background_estimate.smoothness = 1000
    experiment.background_estimate.use_model = 'ignore'
    if calculate:
        experiment.background_estimate.mode = 'auto'
        project.analysis.calculate()
    return project, x, truth, noise, typed, excluded


def authored_grid_terms(experiment, x):
    terms = list(experiment.background_terms)
    assert terms, 'Automatic estimation supplies at least the constant background term'
    order = max(term.order for term in terms)
    coefficients = np.zeros(order + 1)
    for term in terms:
        coefficients[term.order] = term.coef.value
    if experiment.background_type == 'chebyshev':
        low, high = basis(experiment)
        t = 2 * (x - low) / (high - low) - 1
        return chebyshev.chebvander(t, order) * coefficients, np.abs(coefficients)
    (origin,) = basis(experiment)
    contributions = polynomial.polyvander(x / origin - 1, order) * coefficients
    return contributions, np.max(np.abs(contributions), axis=0)


@pytest.mark.parametrize('kind', ['polynomial', 'chebyshev'])
@pytest.mark.parametrize('stretch', RANGES, ids=['measured', 'twice', 'fivefold', 'half'])
@pytest.mark.parametrize('profile', PROFILES)
def test_automatic_background_range_recovers_the_authored_curve(tmp_path, profile, stretch, kind):
    project, x, truth, noise, _, _ = configure(tmp_path, profile, kind, stretch, gap=False)
    experiment = project.experiment
    drawn = np.asarray(experiment.data.intensity_bkg)
    assert np.asarray(experiment.data.calc_status).tolist() == ['incl'] * len(x), (
        'Every authored sample belongs to the displayed background'
    )
    np.testing.assert_allclose(
        drawn,
        truth,
        atol=noise,
        rtol=0,
        err_msg='The displayed background stays inside the authored counting noise',
    )
    contributions, sizes = authored_grid_terms(experiment, x)
    assert np.max(sizes) <= 10 * np.max(np.abs(truth)), (
        'Individual background terms stay on the scale of the authored background'
    )
    np.testing.assert_allclose(
        contributions.sum(axis=1),
        drawn,
        atol=noise / 20,
        rtol=0,
        err_msg='The displayed curve uses the range and the terms published by the model',
    )
    held_basis = basis(experiment)
    project.save_as(tmp_path / 'reopened')
    reopened = edi.Project.load(tmp_path / 'reopened')
    reopened.analysis.calculate()
    assert basis(reopened.experiment) == held_basis, (
        'Reopening preserves the range that belongs to the saved terms'
    )
    np.testing.assert_allclose(
        reopened.experiment.data.intensity_bkg,
        drawn,
        atol=noise / 10,
        rtol=0,
        err_msg='Saving and reopening preserve the curve to a small fraction of its noise',
    )


@pytest.mark.parametrize('kind', ['polynomial', 'chebyshev'])
def test_automatic_background_does_not_regress_across_an_excluded_middle(tmp_path, kind):
    project, x, truth, _, _, (gap,) = configure(tmp_path, 'hump', kind, 5, gap=True)
    experiment = project.experiment
    included = (x < gap[0]) | (x > gap[1])
    assert np.array_equal(np.asarray(experiment.data.calc_status) == 'incl', included), (
        'The middle of the measured grid is excluded from the estimate'
    )
    visible_limit, gap_limit = GAP_27_1[kind]
    drawn = np.asarray(experiment.data.intensity_bkg)
    visible_error = np.max(np.abs(drawn[included] - truth[included]))
    assert visible_error <= visible_limit, (
        'The estimate on both measured sides is no worse than 27.1'
    )
    contributions, _ = authored_grid_terms(experiment, x)
    gap_error = np.max(np.abs(contributions.sum(axis=1)[~included] - truth[~included]))
    assert gap_error <= gap_limit, 'The curve through the excluded middle is no worse than 27.1'


@pytest.mark.parametrize('kind', ['polynomial', 'chebyshev'])
def test_automatic_background_keeps_a_typed_range_for_a_two_term_line(tmp_path, kind):
    project, _, truth, noise, typed, _ = configure(tmp_path, 'line', kind, 2, gap=False, cap=2)
    experiment = project.experiment
    np.testing.assert_allclose(
        experiment.data.intensity_bkg,
        truth,
        atol=noise,
        rtol=0,
        err_msg='Two terms follow the independently authored line within its noise',
    )
    assert basis(experiment) == typed, 'An ordinary two-term estimate keeps its typed basis'


def background_messages(seen, captured):
    return [
        *(str(item.message) for item in seen),
        *captured.out.splitlines(),
        *captured.err.splitlines(),
    ]


def range_notices(messages):
    return [
        message
        for message in messages
        if re.search(r'(?i)\bbackground\b', message)
        and re.search(r'(?i)\b(?:range|domain|span)\b', message)
        and re.search(r'(?i)\breplaced\b', message)
        and re.search(r'(?i)\b(?:points|measured|observed|data)\b', message)
    ]


@pytest.mark.parametrize('reference', ['alias', 'constraint'])
def test_automatic_background_keeps_a_referenced_term(tmp_path, capfd, reference):
    project, _, _, _, typed, _ = configure(
        tmp_path, 'hump', 'chebyshev', 5, gap=False, calculate=False
    )
    experiment = project.experiment
    aliases = project.analysis.aliases
    constraints = project.analysis.constraints
    target = 'bank.background.linear.coef'
    term = next(term for term in experiment.background_terms if term.id == 'linear')
    assert (term.order, term.coef.value) == (1, 3.25), 'The fixture authors the linear term'
    aliases.create(id='held_line', param=term.coef)
    assert aliases['held_line'].parameter_unique_name == target
    assert aliases['held_line'].param.value == 3.25
    if reference == 'constraint':
        constraints.create(expression='held_line = 6.5')
    capfd.readouterr()
    with warnings.catch_warnings(record=True) as seen:
        warnings.simplefilter('always')
        experiment.background_estimate.mode = 'auto'
        project.analysis.calculate()
    assert basis(experiment) == typed, 'A referenced term keeps its original background basis'
    assert aliases['held_line'].parameter_unique_name == target, (
        'A background refresh preserves the reference to the same term'
    )
    assert aliases['held_line'].param is not None, (
        'The preserved background reference still resolves to a real parameter'
    )
    kept = next((term for term in experiment.background_terms if term.id == 'linear'), None)
    expected_value = 6.5 if reference == 'constraint' else 3.25
    assert kept is not None and (kept.order, kept.coef.value) == (1, expected_value), (
        'Automatic estimation preserves the named coefficient and its governing value'
    )
    assert aliases['held_line'].param.value == expected_value
    if reference == 'constraint':
        assert constraints['held_line'].enabled and constraints['held_line'].expression == (
            'held_line = 6.5'
        ), 'The saved constraint still governs its original coefficient'
    messages = background_messages(seen, capfd.readouterr())
    kept_range = (
        f'range {typed[0]:g} to {typed[1]:g} does not suit the data and was kept, '
        'because a relation names one of its terms'
    )
    assert any(kept_range in message for message in messages), (
        'The notice explains why the authored range was kept'
    )
    assert not range_notices(messages), (
        'Preserving a referenced basis emits no notice claiming a range change'
    )


def test_automatic_background_reports_replacing_an_oversized_domain(tmp_path, capfd):
    normal, _, _, noise, _, _ = configure(tmp_path / 'measured', 'hump', 'chebyshev', 1, gap=False)
    capfd.readouterr()
    with warnings.catch_warnings(record=True) as seen:
        warnings.simplefilter('always')
        project, x, _, _, declared, _ = configure(
            tmp_path / 'wide', 'hump', 'chebyshev', 5, gap=False
        )
    assert basis(project.experiment) == (x[0], x[-1]), (
        'Oversized terms retry in the domain of the measured points'
    )
    notices = range_notices(background_messages(seen, capfd.readouterr()))
    assert len(notices) == 1, 'One adoption of the measured range gives the user one notice'
    change = f'range {declared[0]:g} to {declared[1]:g} was replaced by {x[0]:g} to {x[-1]:g}'
    assert change in notices[0], 'The notice identifies the typed range and its replacement'
    assert len(project.experiment.background_terms) == len(normal.experiment.background_terms), (
        'A range retry keeps the order of the estimate on the measured domain'
    )
    np.testing.assert_allclose(
        project.experiment.data.intensity_bkg,
        normal.experiment.data.intensity_bkg,
        atol=noise / 10,
        rtol=0,
        err_msg='A range retry gives the same curve as estimating on the measured domain',
    )


def test_automatic_polynomial_keeps_a_usable_origin_on_a_symmetric_axis(tmp_path):
    project, x, truth, noise, _, _ = configure(tmp_path, 'symmetric', 'polynomial', 5, gap=False)
    (origin,) = basis(project.experiment)
    assert origin is not None and np.isfinite(origin) and origin != 0, (
        'A zero midpoint must not become an unusable polynomial origin'
    )
    assert np.array_equal(project.experiment.data.axis(), x), (
        'The corrected instrument still publishes the authored axis symmetric about zero'
    )
    np.testing.assert_allclose(
        project.experiment.data.intensity_bkg,
        truth,
        atol=noise,
        rtol=0,
        err_msg='The polynomial remains usable and follows the signed-axis background',
    )
