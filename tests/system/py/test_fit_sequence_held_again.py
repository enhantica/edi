# SPDX-License-Identifier: BSD-3-Clause
"""What Auto fit holds, what stays fitted, and what it compares its end with (ADR-0171).

A background point is never held for being uncertain: no model does without it. A width below zero
is held at zero. The expected fits of the background come from linear least squares in the fixture.
"""

import shutil

import edi
import numpy as np
import pytest

from tests.fixtures.assistant_sequence.held_terms import CASES, best, project_files
from tests.fixtures.assistant_sequence.sequence_rule_projects import write_files

STRONG = 0.99
PROFILE = 'experiment.instrument_profile.'


def load(folder, name):
    write_files(folder / name, project_files(name))
    return edi.Project.load(str(folder / name))


def values_of(project):
    return [point.intensity.value for point in project.experiments[0].background]


@pytest.mark.parametrize('name', CASES)
def test_uncertain_background_points_stay_fitted(tmp_path, name):
    values, uncertainties, total, correlations = best(name)
    assert np.any(np.abs(values) < 2 * uncertainties), 'A point is within two s.u. of zero'
    strong = np.max(np.abs(correlations - np.eye(len(values))))
    assert (strong > STRONG) == (name in {'pair', 'three'}), 'Two of these have a strong pair'
    project = load(tmp_path, name)
    report = project.fit_sequence()
    assert report['status'] == 'completed' and not report['held'], 'Nothing is held'
    points = [point.intensity for point in project.experiments[0].background]
    assert all(point.free for point in points), 'Every point stays free'
    # A pair this strong is flat along one direction, so its values are less exact than their sum.
    near = 0.01 * uncertainties
    assert np.all(np.abs([point.value for point in points] - values) < near), (
        'The project ends at the least squares fit of all points'
    )
    assert report['weighted_sum_of_squares'] == pytest.approx(total, rel=1e-6), (
        'The report gives the sum of squares of that fit'
    )
    if strong > STRONG:
        assert abs(report['stages'][-1]['pair']['r']) > STRONG, 'The report names the pair'


def test_stop_in_the_second_fit_leaves_the_project_as_it_was(tmp_path):
    steps = []
    whole = load(tmp_path / 'whole', 'negative').fit_sequence(
        on_iteration=lambda _: steps.append(1)
    )
    assert len(whole['fits']) > 1, 'A width below zero takes a second fit'
    project = load(tmp_path, 'negative')
    folder = tmp_path / 'negative'
    files = {path: path.read_bytes() for path in folder.rglob('*') if path.is_file()}
    before = [(p.value, p.uncertainty, p.free) for p in project.parameters]
    first = whole['fits'][0]['iterations']
    seen = []
    report = project.fit_sequence(
        on_iteration=lambda _: seen.append(1), should_cancel=lambda: len(seen) > first
    )
    assert first < len(seen) < len(steps), 'It was stopped after the first fit, before the end'
    assert report['status'] == 'cancelled', 'The run ends as stopped'
    assert [(p.value, p.uncertainty, p.free) for p in project.parameters] == before, (
        'Every value, uncertainty and free mark is as before the run'
    )
    assert {path: path.read_bytes() for path in folder.rglob('*') if path.is_file()} == files, (
        'The files are as before the run'
    )


def test_a_width_below_zero_ends_at_zero(tmp_path):
    project = load(tmp_path, 'negative')
    report = project.fit_sequence()
    held = {row['path']: (row['rule'], row['value']) for row in report['held']}
    assert held[PROFILE + 'broad_lorentz_x'] == ('negative', 0), (
        'The width coefficient below zero is held at zero'
    )
    assert PROFILE + 'broad_lorentz_x' not in {row['path'] for row in report['parameters']}, (
        'It is not fitted in the result'
    )


@pytest.mark.parametrize(
    'free', [('broad_gauss_w',), ('broad_gauss_w', 'broad_lorentz_y')], ids=['alone', 'followed']
)
def test_the_fit_goes_on_without_a_width_that_ends_worse(tmp_path, free):
    project = load(tmp_path, 'trapped-width')
    for parameter in project.free_parameters:
        parameter.free = False
    profile = project.experiments[0].instrument_profile
    for name in free:
        getattr(profile, name).free = True
    before = [(p.value, p.uncertainty) for p in project.parameters]
    report = project.fit_sequence()
    assert set(report['stages'][0]['tried']) == {PROFILE + name for name in free}, (
        'The fit of everything ticked comes first'
    )
    if len(free) == 1:
        # A width of zero does not change the pattern at first, so the data do not tell it.
        assert (report['status'], report['reason']) == (
            'handed_back',
            'check_failed:undetermined',
        ), 'With no other term the project is given back, and the report says why'
        assert all(row['status'] == 'undone' for row in report['stages']), 'No fit was kept'
        assert [(p.value, p.uncertainty) for p in project.parameters] == before, (
            'The project given back is unchanged'
        )
    else:
        assert report['status'] == 'completed', 'The other width is kept'
        assert [row['path'] for row in report['held']] == [PROFILE + 'broad_gauss_w'], (
            'The width that made the fit worse is held'
        )
        assert [row['path'] for row in report['parameters']] == [PROFILE + 'broad_lorentz_y'], (
            'It fits the other width'
        )


def sum_of_squares(project):
    """Return the weighted sum of squares of the patterns at the project's values."""
    project.calculate()
    return sum(
        ((measured - calculated) / uncertainty) ** 2
        for bank in project.experiments
        for measured, calculated, uncertainty, status in zip(
            bank.data.intensity_meas,
            bank.data.intensity_calc,
            bank.data.intensity_meas_su,
            bank.data.calc_status,
            strict=True,
        )
        if status == 'incl'
    )


@pytest.mark.parametrize('name', ['negative', 'two-negative'], ids=['one-pattern', 'two-together'])
def test_a_width_far_below_zero_ends_at_zero_although_the_fit_gets_worse(tmp_path, name):
    # The start is the best fit, with a width far below zero. No fit without that is as good.
    free = ('broad_lorentz_x', 'broad_lorentz_y')
    reference, terms = fitted_alone(tmp_path / 'reference', name, free)
    before = sum_of_squares(reference)
    for term in terms:
        term.free = not term.name.endswith('_x')
        if term.name.endswith('_x'):
            term.value = 0
    reference.analysis.fit(verbosity='off')
    expected = sum_of_squares(reference)
    assert expected > 1.02 * before, 'Zero for the width costs more than 2 percent'

    project, fitted = fitted_alone(tmp_path / 'auto', name, free)
    report = project.fit_sequence()
    points = sum(
        status == 'incl' for bank in project.experiments for status in bank.data.calc_status
    )
    tried = [row for row in report['stages'] if row['status'] != 'skipped']
    assert tried[0]['chi_square_before'] * (points - len(tried[0]['tried'])) == pytest.approx(
        before, rel=1e-6
    ), 'The first fit starts from the project'
    assert (report['project_restored'], report['status']) == (False, 'completed'), (
        'What the possible value costs does not give the project back'
    )
    assert [term.value for term in fitted if term.name.endswith('_x')] == [0] * (
        len(fitted) // 2
    ), 'The width below zero ends at zero'
    assert sum_of_squares(project) <= 1.0001 * expected, (
        'The end is as good as a plain fit with that width at zero'
    )


def test_a_term_that_is_at_its_best_stays_there(tmp_path):
    project, (rise,) = fitted_alone(tmp_path, 'fitted-rise', ('rise_alpha_1',))
    before, value, uncertainty = sum_of_squares(project), rise.value, rise.uncertainty
    assert value > 2 * uncertainty, 'The pattern tells the term'
    report = project.fit_sequence()
    assert report['status'] == 'completed' and not report['held'], 'It stays fitted'
    assert abs(rise.value - value) < 0.01 * uncertainty, 'A fit from its best value returns there'
    assert sum_of_squares(project) == pytest.approx(before, rel=1e-6), 'The fit is as good'


def fitted_alone(folder, name, free):
    """Return the project after a fit of the terms in `free`, and those terms, free again."""
    project = load(folder, name)
    for parameter in project.free_parameters:
        parameter.free = False
    fitted = [
        getattr(bank.instrument_profile, term) for bank in project.experiments for term in free
    ]
    for bank in project.experiments:
        if name != 'fitted-rise':
            bank.linked_structures[0].scale.value = 9  # as the pattern was calculated
    for parameter in fitted:
        parameter.free = True
    project.analysis.fit(verbosity='off')
    # A fit writes its results beside the project. The run starts from the open project alone.
    shutil.rmtree(folder / name)
    write_files(folder / name, project_files(name))
    for parameter in fitted:
        parameter.free = True
    return project, fitted


def test_a_small_rise_for_a_width_below_zero_stands_and_is_named(tmp_path):
    # The first width is told by the data and just below zero, so it is held at zero for its sign.
    free = ('broad_lorentz_x', 'broad_lorentz_y')
    project, fitted = fitted_alone(tmp_path, 'just-negative', free)
    assert fitted[0].value < -2 * fitted[0].uncertainty, 'The start has it below zero'
    before = sum_of_squares(project)
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'The run ends with a result'
    held = {row['path']: (row['rule'], row['value']) for row in report['held']}
    assert held == {PROFILE + 'broad_lorentz_x': ('negative', 0)}, 'It is held at zero'
    after = sum_of_squares(project)
    assert 1 < after / before < 1.02, 'The end is a little above the start, below 2 percent'
    rise = report['rise']
    assert (rise['weighted_sum_of_squares_start'], rise['weighted_sum_of_squares']) == (
        pytest.approx(before, rel=1e-6),
        pytest.approx(after, rel=1e-6),
    ), 'The report says from where to where the sum rose'
    assert [row['path'] for row in rise['held']] == [PROFILE + 'broad_lorentz_x'], (
        'It names the held width with the rise'
    )
