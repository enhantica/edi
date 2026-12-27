"""Check that the sequence keeps what an earlier fit found (ADR-0124).

A run with marked terms fits them all at once and then by groups. After a fit neither can find
anything better, so what the fit found stays.
"""

import edi
import pytest

from tests.fixtures.assistant_sequence.determined_terms import (
    GAUSS_W,
    LORENTZ_Y,
    RISE,
    RISE_1,
    RISE_SCALE,
    SCALE,
    X,
    Y,
    determined_pattern,
)
from tests.fixtures.assistant_sequence.sequence_rule_projects import plain_fit


def held_rows(report):
    return {row['path']: row for row in report['held']}


def fitted_pattern(folder, variant, names):
    """Fit the scale and the named terms of a pattern, and give the project and that fit."""
    folder = determined_pattern(folder, variant)
    project = edi.Project.load(folder)
    for parameter in project.free_parameters:
        parameter.free = False
    experiment = project.experiments[0]
    experiment.linked_structures[0].scale.free = True
    for name in names:
        getattr(experiment.instrument_profile, name).free = True
    return project, plain_fit(project, folder)


def test_a_fitted_width_that_a_stage_cannot_improve_keeps_its_value(tmp_path):
    names = ['broad_gauss_w', 'broad_lorentz_y']
    project, plain = fitted_pattern(tmp_path, 'fitted-width', names)
    profile = project.experiments[0].instrument_profile
    fitted = profile.broad_lorentz_y.value
    # The authored value lies within the uncertainty of the fit, 0.055.
    assert fitted == pytest.approx(LORENTZ_Y, abs=0.01) and profile.broad_lorentz_x.value == 0, (
        'The plain fit finds the width the pattern was calculated with, and X was never fitted'
    )
    report = project.fit_sequence(givens={'subset': [SCALE, GAUSS_W, X, Y]})
    trials = [row for row in report['stages'] if Y in row['tried']]
    beside = [row for row in trials if X in row['tried']]
    assert beside and not any(Y in row['accepted'] for row in beside), (
        'The width is tried, and no trial beside X finds a better one'
    )
    assert any(row['accepted'] == [Y] for row in trials), 'It is fitted once more without X'
    width = profile.broad_lorentz_y
    assert width.free and Y not in held_rows(report), 'The width the pattern shows stays fitted'
    assert abs(width.value - fitted) < 1e-3 * width.uncertainty, (
        'The width stays where the plain fit put it, because nothing else fits better'
    )
    assert report['reduced_chi_square'] == pytest.approx(plain.reduced_chi_square, rel=1e-6), (
        'The run ends where the plain fit did'
    )
    assert held_rows(report)[X]['value'] == profile.broad_lorentz_x.value == 0, (
        'A width term without a fitted value stays at zero'
    )
    assert report['status'] == 'completed', 'The sequence runs to its end'
    assert max(row['rwp'] for row in report['fits']) <= plain.rwp * (1 + 1e-6), (
        'No fit of the sequence ends higher than the plain fit'
    )


def test_a_higher_order_rate_that_a_stage_cannot_improve_keeps_its_value(tmp_path):
    project, plain = fitted_pattern(tmp_path, 'fitted-rise', ['rise_alpha_1'])
    rate = project.experiments[0].instrument_profile.rise_alpha_1
    fitted = rate.value
    # The authored value lies within the uncertainty of the fit, 0.019.
    assert fitted == pytest.approx(RISE_1, abs=0.01), (
        'The plain fit finds the rate the pattern was calculated with'
    )
    report = project.fit_sequence(givens={'subset': [RISE_SCALE, RISE]})
    assert rate.free and RISE not in held_rows(report), 'The rate the pattern shows stays fitted'
    assert abs(rate.value - fitted) < 1e-3 * rate.uncertainty, (
        'The rate stays where the plain fit put it, because nothing else fits better'
    )
    assert report['status'] == 'completed', 'The sequence runs to its end'
    assert max(row['rwp'] for row in report['fits']) <= plain.rwp * (1 + 1e-6), (
        'No fit of the sequence ends higher than the plain fit'
    )


def test_a_higher_order_rate_that_was_never_fitted_stays_at_zero(tmp_path):
    project, _ = fitted_pattern(tmp_path, 'no-rise', [])
    rate = project.experiments[0].instrument_profile.rise_alpha_1
    assert rate.value == 0, 'The project has no rate to keep'
    report = project.fit_sequence(givens={'subset': [RISE_SCALE, RISE]})
    trials = [row for row in report['stages'] if RISE in row['tried']]
    assert trials and not any(RISE in row['accepted'] for row in trials), (
        'The rate is tried, and no trial keeps it'
    )
    assert held_rows(report)[RISE]['value'] == rate.value == 0, (
        'A rate the pattern does not need is tried and goes back to zero'
    )
    assert report['status'] == 'completed', 'The sequence runs to its end'
