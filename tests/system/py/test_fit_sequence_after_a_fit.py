"""Check that the sequence keeps what an earlier fit found (ADR-0124).

A run with marked terms fits them all at once and then by groups. After a fit neither can find
anything better, so what the fit found stays.
"""

import shutil
from pathlib import Path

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

EXAMPLE = (
    Path(__file__).parents[3]
    / 'tests/fixtures/projects/pd-neut-cwl_lab6-11b-echidna_basic/project'
)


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


def lab6(folder):
    """Give LaB6 with nothing marked. Its peaks have a clear Lorentzian Y, and X falls below 0."""
    shutil.copytree(EXAMPLE, folder)
    project = edi.Project.load(str(folder))
    unmark(project)
    return project


def unmark(project):
    for parameter in project.free_parameters:
        parameter.free = False


def fitted_terms(project):
    """Return the value and the uncertainty of each fitted term by its place in the project."""
    return {
        place: (parameter.value, parameter.uncertainty)
        for place, parameter in enumerate(project.parameters)
        if parameter.free
    }


def check_that_nothing_is_lost(project, before, report):
    after = fitted_terms(project)
    clear = {place for place, (value, su) in before.items() if abs(value) > 2 * su}
    width = project.experiments[0].instrument_profile.broad_lorentz_y
    assert width.free and width.value > 20 * width.uncertainty, 'The clear width stays fitted'
    lost = [project.parameters[place].name for place in sorted(clear - set(after))]
    assert not lost, 'Each term the pattern shows at two uncertainties or more stays fitted'
    for place in clear:
        (value, su), (now, now_su) = before[place], after[place]
        assert abs(now - value) < 0.1 * su, 'It stays where the first fit put it'
        assert now_su == pytest.approx(su, rel=0.02), 'Its uncertainty is that of the first fit'
    assert report['status'] == 'completed', 'The run gives a result'


def test_what_a_plain_fit_found_stays_fitted_with_nothing_marked(tmp_path):
    folder = tmp_path / 'project'
    project = lab6(folder)
    bank, structure = project.experiments[0], project.structure
    profile = bank.instrument_profile
    boron, lanthanum = structure.atom_sites['B'], structure.atom_sites['La']
    for parameter in (
        structure.cell.length_a,
        boron.fract_x,
        boron.adp_iso,
        lanthanum.adp_iso,
        bank.linked_structures[0].scale,
        bank.instrument.calib_twotheta_offset,
        profile.broad_gauss_u,
        profile.broad_gauss_v,
        profile.broad_gauss_w,
        profile.broad_lorentz_y,
        profile.asym_fcj_sl,
        *(term.coef for term in bank.background_terms),
    ):
        parameter.free = True
    plain_fit(project, folder)
    # The two apertures differ now, and Auto fit leaves two different ones as they are. So the fit
    # to compare with has them given too.
    profile.asym_fcj_sl.free = False
    plain = plain_fit(project, folder)
    before = fitted_terms(project)
    unmark(project)
    report = project.fit_sequence()
    total = plain.reduced_chi_square * (report['n_points'] - len(plain.values))
    assert report['weighted_sum_of_squares'] <= 1.0001 * total, (
        'The run ends no higher than the plain fit'
    )
    check_that_nothing_is_lost(project, before, report)


def test_a_second_run_keeps_what_the_first_found(tmp_path):
    folder = tmp_path / 'project'
    project = lab6(folder)
    first = project.fit_sequence()
    before = fitted_terms(project)
    # The run saved the project. The files go back to those of the example, the project stays.
    shutil.rmtree(folder)
    shutil.copytree(EXAMPLE, folder)
    unmark(project)
    second = project.fit_sequence()
    assert second['weighted_sum_of_squares'] <= 1.0001 * first['weighted_sum_of_squares'], (
        'The second run ends no higher than the first'
    )
    check_that_nothing_is_lost(project, before, second)
