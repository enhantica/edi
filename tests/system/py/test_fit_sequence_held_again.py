# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit frees the terms it held as undetermined once more at its end (ADR-0124).

A term is kept free there when it lowers the sum of squares by more than 4 times the reduced
chi-square of the fit with it. The expected fits come from linear least squares in the fixture.
"""

import shutil

import edi
import numpy as np
import pytest

from tests.fixtures.assistant_sequence.held_terms import CASES, best, project_files, term
from tests.fixtures.assistant_sequence.sequence_rule_projects import write_files

TOLD = 4
STRONG = 0.99
PROFILE = 'experiment.instrument_profile.'


def load(folder, name):
    write_files(folder / name, project_files(name))
    return edi.Project.load(str(folder / name))


def values_of(project):
    return [point.intensity.value for point in project.experiments[0].background]


def fall(name, held, freed):
    """Return how far the fit with `freed` held no more lowers the sum of squares."""
    before = best(name, held)[2]
    after = best(name, freed)[2]
    free = len(CASES[name][2]) - len(freed)
    return (before - after) / (after / (len(CASES[name][0]) - free))


def end_rows(report):
    return [row for row in report['terminal_trials'] if 'gain' in row]


def check_result(project, report, name, held):
    values, _, total, _ = best(name, held)
    assert report['status'] == 'completed', 'Auto fit runs to its end'
    assert {row['path']: (row['rule'], row['value']) for row in report['held']} == {
        term(number): ('undetermined', CASES[name][2][number - 1]) for number in held
    }, 'The terms the end did not free stay held at their start, with the reason'
    assert values_of(project) == pytest.approx(values, rel=1e-6), (
        'The project ends at the least squares fit of the other terms'
    )
    assert report['weighted_sum_of_squares'] == pytest.approx(total, rel=1e-6), (
        'The report gives the sum of squares of that fit'
    )


def test_a_freed_term_takes_the_place_of_a_kept_one(tmp_path):
    values, uncertainties, _, _ = best('swap')
    told = np.abs(values) / uncertainties
    assert told[1] < told[2] < 2 < told[0], 'Both inner terms are uncertain, the second more'
    assert fall('swap', (2,), (3,)) > TOLD, 'Holding the third instead fits clearly better'
    project = load(tmp_path, 'swap')
    report = project.fit_sequence()
    check_result(project, report, 'swap', (3,))
    row = end_rows(report)[-1]
    assert (row['status'], row['tried'], row['retry_removed']) == (
        'accepted',
        [term(2)],
        [term(3)],
    ), 'The last trial frees the second term and holds the third in its place'
    assert row['gain'] == pytest.approx(fall('swap', (2,), (3,)), rel=1e-6), (
        'The row says how far the sum of squares fell'
    )
    assert report['weighted_sum_of_squares'] < best('swap', (2,))[2], (
        'The sum of squares is lower than with the second term held'
    )


def test_a_freed_term_that_ends_in_a_strong_pair_is_held_again(tmp_path):
    assert abs(best('pair')[3][1, 2]) > STRONG, 'With both free they cannot be told apart'
    assert fall('pair', (2,), ()) > TOLD, 'The correlation alone speaks against the freed term'
    project = load(tmp_path, 'pair')
    report = project.fit_sequence()
    check_result(project, report, 'pair', (2,))
    row = end_rows(report)[-1]
    assert (row['status'], row['tried'], row['reason']) == (
        'rejected',
        [term(2)],
        'correlation_after_retry',
    ), 'The trial is refused for the correlation'
    assert report['terminal_trials'][-1]['name'] == 'refit', (
        'The kept terms are fitted once more after the refused trial'
    )


def test_two_terms_that_are_each_told_by_the_data_both_stay_free(tmp_path):
    values, uncertainties, _, _ = best('both')
    assert np.all(np.abs(values[1:3]) < 2 * uncertainties[1:3]), 'Both are about zero'
    assert min(fall('both', (2, 3), (3,)), fall('both', (3,), ())) > TOLD, (
        'Each lowers the sum of squares clearly, also with the other one free'
    )
    project = load(tmp_path, 'both')
    report = project.fit_sequence()
    check_result(project, report, 'both', ())
    assert [(row['tried'], row['status']) for row in end_rows(report)] == [
        ([term(2)], 'accepted'),
        ([term(3)], 'accepted'),
    ], 'One after the other is freed and kept'


def test_each_of_three_held_terms_is_judged_when_all_together_are_refused(tmp_path):
    assert abs(best('three')[3][7, 8]) > STRONG, 'All free, the last pair is too correlated'
    assert fall('three', (3, 5, 8), (3, 8)) < TOLD, 'The fifth term brings nothing'
    project = load(tmp_path, 'three')
    report = project.fit_sequence()
    check_result(project, report, 'three', (3, 5, 8))
    rows = end_rows(report)
    assert len(rows[0]['tried']) > 2 and rows[0]['status'] == 'rejected', (
        'The fit of all held terms comes first and is refused'
    )
    kept = [row['tried'] for row in rows if row['status'] == 'accepted']
    assert sorted(kept) == [[term(2)], [term(6)]], 'The two terms the data tell are freed alone'
    assert [term(8)] in [row['tried'] for row in rows if row['status'] == 'rejected'], (
        'The strongly correlated one is tried alone and refused'
    )


def test_stop_during_the_last_trial_leaves_the_project_as_it_was(tmp_path):
    steps = []
    load(tmp_path / 'whole', 'swap').fit_sequence(on_iteration=lambda _: steps.append(1))
    project = load(tmp_path, 'swap')
    folder = tmp_path / 'swap'
    files = {path: path.read_bytes() for path in folder.rglob('*') if path.is_file()}
    before = [(p.value, p.uncertainty, p.free) for p in project.parameters]
    seen = []
    report = project.fit_sequence(
        on_iteration=lambda _: seen.append(1), should_cancel=lambda: len(seen) >= len(steps) - 1
    )
    assert report['status'] == 'cancelled', 'The run ends as stopped'
    assert end_rows(report), 'It was stopped in the last trial, not before'
    assert [(p.value, p.uncertainty, p.free) for p in project.parameters] == before, (
        'Every value, uncertainty and free mark is as before the run'
    )
    assert {path: path.read_bytes() for path in folder.rglob('*') if path.is_file()} == files, (
        'The files are as before the run'
    )


def test_a_width_held_for_its_sign_is_not_freed_at_the_end(tmp_path):
    project = load(tmp_path, 'negative')
    report = project.fit_sequence()
    held = {row['path']: (row['rule'], row['value']) for row in report['held']}
    assert held[PROFILE + 'broad_lorentz_x'] == ('negative', 0), (
        'The width coefficient below zero is held at zero'
    )
    assert all(PROFILE + 'broad_lorentz_x' not in row['tried'] for row in end_rows(report)), (
        'The end tries only terms held as undetermined'
    )


@pytest.mark.parametrize(
    'free', [('broad_gauss_w',), ('broad_gauss_w', 'broad_lorentz_y')], ids=['alone', 'followed']
)
def test_the_fit_goes_on_after_a_stage_that_rose(tmp_path, free):
    project = load(tmp_path, 'trapped-width')
    for parameter in project.free_parameters:
        parameter.free = False
    profile = project.experiments[0].instrument_profile
    for name in free:
        getattr(profile, name).free = True
    before = [(p.value, p.uncertainty) for p in project.parameters]
    report = project.fit_sequence()
    rose = [row for row in report['stages'] if row['status'] == 'undone']
    assert [(row['tried'], row['reason']) for row in rose] == [
        ([PROFILE + 'broad_gauss_w'], 'objective_rose')
    ], 'The stage that ended above its start is undone'
    assert report['one_fit'] and set(report['one_fit']['tried']) == {PROFILE + n for n in free}, (
        'The one fit of everything still runs'
    )
    if len(free) == 1:
        assert (report['status'], report['reason']) == ('handed_back', 'objective_rose'), (
            'With no other term the project is given back, and the report says why'
        )
        assert [(p.value, p.uncertainty) for p in project.parameters] == before, (
            'The project given back is unchanged'
        )
    else:
        assert report['status'] == 'completed', 'The later stage is kept'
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


@pytest.mark.parametrize(
    ('name', 'free', 'reason'),
    [
        ('negative', ('broad_lorentz_x', 'broad_lorentz_y'), 'objective_rose'),
        ('two-negative', ('broad_lorentz_x', 'broad_lorentz_y'), 'engine_refusal'),
        ('fitted-rise', ('rise_alpha_1',), 'no_remaining_subset'),
    ],
    ids=['one-pattern', 'two-together', 'rise-term'],
)
def test_the_end_is_compared_with_the_project_before_a_term_is_put_to_zero(
    tmp_path, name, free, reason
):
    # The first stage starts its term from zero. The project before that is where the run began.
    project, fitted = fitted_alone(tmp_path, name, free)
    before, values = sum_of_squares(project), [parameter.value for parameter in fitted]
    report = project.fit_sequence()
    assert sum_of_squares(project) <= 1.02 * before, (
        f'The project may not end more than 2 percent above {before:.6g}, where it began: '
        f'{report["status"]} at {report["weighted_sum_of_squares"]}'
    )
    tried = [row for row in report['stages'] if row['status'] != 'skipped']
    points = sum(
        status == 'incl' for bank in project.experiments for status in bank.data.calc_status
    )
    assert tried[0]['chi_square_before'] * (points - len(tried[0]['tried'])) == pytest.approx(
        before, rel=1e-6
    ), 'The first stage starts from the project, not from its own first fit'
    # Regression pin, recorded on 26 December 2026: no stage fits better, so each comes back.
    ending = (report['project_restored'], report['status'], report['reason'])
    assert ending == (True, 'handed_back', reason), (
        'The run ends as it did when this was recorded, with the same reason'
    )
    assert {row['path'].rsplit('.', 1)[1] for row in report['held']} == set(free), (
        'It names every term it could not fit better'
    )
    assert [parameter.value for parameter in fitted] == values, 'The values are as before'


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


def test_a_small_rise_undoes_a_stage_when_no_undetermined_term_explains_it(tmp_path):
    # The first width is told by the data and just below zero, so it is held at zero for its sign.
    free = ('broad_lorentz_x', 'broad_lorentz_y')
    project, _fitted = fitted_alone(tmp_path, 'just-negative', free)
    before = sum_of_squares(project)
    report = project.fit_sequence()
    refused = [row for row in report['stages'] if row['status'] == 'undone']
    assert refused and refused[-1]['tried'] == [PROFILE + 'broad_lorentz_y'], (
        'The other width is fitted with the first at zero'
    )
    assert refused[-1]['reason'] == 'objective_rose', 'Its stage is undone, for it rose'
    rise = refused[-1]['chi_square_after'] / refused[-1]['chi_square_before']
    assert 1 < rise < 1.02, 'The rise is a small one, below 2 percent'
    held = {row['path']: row['rule'] for row in report['held']}
    assert held[PROFILE + 'broad_lorentz_x'] == 'negative', 'The first width is held for its sign'
    assert sum_of_squares(project) == pytest.approx(before, rel=1e-9), (
        'The project is no worse than it was'
    )
