# SPDX-License-Identifier: BSD-3-Clause
"""Fit made patterns whose cell and profile can move the same peaks."""

import re
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.sequence_rule_projects import write_files
from tests.fixtures.auto_fit_cell.examples import (
    EXAMPLES,
    cells_of,
    named,
    profile_terms,
    without_use,
)
from tests.fixtures.auto_fit_cell.projects import (
    CASES,
    JOINT_GOOD,
    OFFSET_CASES,
    best,
    paths,
    profile_of,
    project_files,
)

NEUTRON_TIME = ['pd-neut-tof_cecoal-polaris', 'pd-neut-tof_si-sepd']
GOOD_OFFSET = 'experiments[good].instrument.calib_twotheta_offset'
TROUBLED_OFFSET = 'experiments[troubled].instrument.calib_twotheta_offset'
GOOD_ADP = 'structures[fe].atom_sites[Fe].adp_iso'


def load(folder, name):
    write_files(folder / name, project_files(name))
    return edi.Project.load(str(folder / name))


def fitted(folder, name):
    report = load(folder, name).fit_sequence()
    assert (report['status'], report['project_restored']) == ('completed', False), 'It is a result'
    return report


def put_back(report, name):
    """Return the terms of the profile that the report does not fit."""
    still = {row['path'] for row in report['parameters']}
    return [term for term in profile_of(name) if paths(name)[term] not in still]


def value_of(report, name, term):
    (row,) = [row for row in report['parameters'] if row['path'] == paths(name)[term]]
    return row['value'], row['su']


@pytest.mark.parametrize('name', CASES)
def test_the_cell_is_that_of_the_best_fit_and_the_true_one(tmp_path, name):
    report = fitted(tmp_path, name)
    values, uncertainties, total = best(name, *put_back(report, name))
    cell, su = value_of(report, name, 'a')
    assert cell == pytest.approx(values['a'], abs=uncertainties['a'] / 2), (
        'The cell is that of the best fit of these terms'
    )
    assert su == pytest.approx(uncertainties['a'], rel=0.1), 'So is its uncertainty'
    assert abs(cell - CASES[name].truth['a']) < 3 * su, 'The cell is the true one'
    assert report['weighted_sum_of_squares'] <= 1.01 * total, 'The whole fit is as good'
    # No term goes back to its start value for the cell, only one the pattern cannot tell.
    assert total <= best(name)[2] + 4 * len(put_back(report, name)), 'A term not fitted has no use'


def test_a_correlated_cell_needs_no_warning_or_extra_fit(tmp_path):
    name = 'rise-known'
    path = paths(name)
    project = load(tmp_path, name)
    seen = []
    report = project.fit_sequence(
        givens={'subset': [path['a'], path['rise_1']]}, on_iteration=seen.append
    )
    assert report['status'] == 'completed' and len(report['fits']) == 1, (
        'The cell and pulse rise can be fitted together in one attempt'
    )
    pair = report['stages'][0]['pair']
    assert {pair['first'], pair['second']} == {path['a'], path['rise_1']} and (
        (8 / 9) ** 0.5 < abs(pair['r']) < 0.99
    ), 'The fit still records the pair that triples the uncertainty of the cell'
    assert f'Strongest pair {pair["first"]} / {pair["second"]}' in report['table'], (
        'The text still shows the correlation'
    )
    saved = tmp_path / 'saved'
    project.save_as(saved)
    analysis = (saved / 'analysis/analysis.edi').read_text(encoding='utf-8')
    iterations = re.findall(r'(?m)^_fit_result\.iterations\s+(\d+)', analysis)
    assert (
        iterations and int(iterations[-1]) == len(seen) == report['fits'][0]['iterations'] > 0
    ), 'The saved total accounts for the one visible fit, with no silent trial'
    warning = 'The cell is uncertain:'
    assert (
        'blurred_cell' not in report
        and warning not in report['table']
        and all(warning not in hint for hint in report.get('hints', []))
    ), 'The report gives no warning about the uncertain cell'


@pytest.mark.parametrize(('name', 'term'), [('angle-weak', 'zero'), ('time-weak', 'offset')])
def test_an_offset_below_two_uncertainties_stays_free(tmp_path, name, term):
    case = OFFSET_CASES[name]
    values, uncertainties, _ = case.best()
    expected, expected_su = values[term], uncertainties[term]
    assert 0 < abs(expected) < 2 * expected_su, (
        'The independent least-squares fit puts the nonzero offset below two uncertainties'
    )
    project = load(tmp_path, name)
    path = paths(name)[term]
    report = project.fit_sequence(givens={'subset': [path]})
    offset = getattr(project.experiments[0].instrument, path.rsplit('.', 1)[1])
    assert report['status'] == 'completed' and offset.free and not report['held'], (
        'Auto fit keeps this offset free in the project and reports a result without a hold'
    )
    value, uncertainty = value_of(report, name, term)
    assert value == pytest.approx(expected, abs=0.05 * expected_su), (
        'The result gives the offset of the independently made pattern'
    )
    assert uncertainty == pytest.approx(expected_su, rel=0.05), (
        'The reported offset has the expected finite uncertainty'
    )
    assert abs(value - case.truth[term]) < uncertainty and 0 < abs(value) < 2 * uncertainty, (
        'The fitted offset agrees with the authored shift and is still below the old threshold'
    )


def test_a_user_fixed_offset_keeps_its_value(tmp_path):
    name = 'angle-fixed'
    case = OFFSET_CASES[name]
    project = load(tmp_path, name)
    offset = project.experiments[0].instrument.calib_twotheta_offset
    zero, scale = (paths(name)[term] for term in ('zero', 'scale'))
    report = project.fit_sequence(givens={'subset': [scale, zero], 'fixed': [zero]})
    assert report['status'] == 'completed' and [row['path'] for row in report['parameters']] == [
        scale
    ], 'Auto fit fits the scale alone when the user explicitly fixes the offset'
    assert all(zero not in row['tried'] for row in report['stages']), (
        'The explicit hold rules the offset out of every attempt'
    )
    assert not offset.free and offset.value == case.truth['zero'], (
        'The project keeps the fixed nonzero offset that made the pattern'
    )
    assert [
        (row['path'], row['rule'].rsplit(':', 1)[-1], row['value']) for row in report['held']
    ] == [(zero, 'user_fixed', case.truth['zero'])], (
        'The held list preserves the user instruction and starting offset'
    )
    assert '2θ offset (fixed by the user)' in report['steps'][0]['reason'], (
        'The first step names the offset and says the user fixed it'
    )


def test_a_strongly_correlated_offset_is_held_with_its_reason(tmp_path):
    name = 'angle-correlated'
    project = load(tmp_path, name)
    zero, cell = (paths(name)[term] for term in ('zero', 'a'))
    report = project.fit_sequence(givens={'subset': [cell, zero]})
    pair = report['stages'][0]['pair']
    assert {pair['first'], pair['second']} == {cell, zero} and abs(pair['r']) > 0.99, (
        'The one-peak attempt measures a strong correlation of the cell and the offset'
    )
    assert report['status'] == 'completed' and [row['path'] for row in report['parameters']] == [
        cell
    ], 'The run keeps the cell fit and holds the offset'
    assert [(row['path'], row['rule'], row['value']) for row in report['held']] == [
        (zero, 'correlated', OFFSET_CASES[name].start['zero'])
    ], 'The report gives the starting offset and names the correlation as the reason for the hold'
    assert any(
        f'correlated:{zero} {cell}' in row['reason'].split('; ') for row in report['stages']
    ), 'The stage explaining the hold identifies both directions of the measured pair'
    assert any(
        '2θ offset (strongly correlated with a)' in row['reason'] for row in report['steps']
    ), 'The steps name the held offset and the cell length it is correlated with'
    offset = project.experiments[0].instrument.calib_twotheta_offset
    assert not offset.free and offset.value == OFFSET_CASES[name].start['zero'], (
        'The accepted project holds the offset at its starting value'
    )


def test_an_offset_without_uncertainty_is_undetermined_and_keeps_its_start(tmp_path):
    name = 'angle-no-bragg'
    project = load(tmp_path, name)
    zero, level = (paths(name)[term] for term in ('zero', 'level'))
    report = project.fit_sequence(givens={'subset': [zero, level]})
    first = report['stages'][0]
    assert set(first['tried']) == {zero, level} and first['pair'] is None, (
        'The flat pattern gives no uncertainty for the offset and furnishes no correlation pair'
    )
    assert report['status'] == 'completed' and first['accepted'] == [level], (
        'The background converges even though the offset of the absent peaks cannot be fitted'
    )
    assert [(row['path'], row['rule'], row['value']) for row in report['held']] == [
        (zero, 'undetermined', OFFSET_CASES[name].start['zero'])
    ], 'The held record attributes this offset to missing information in the data'
    assert '2θ offset (not determined by the data)' in report['steps'][0]['reason'], (
        'The step gives the reason for the missing uncertainty'
    )
    assert not any(
        note['title'] == 'Held at 0' and zero in note['paths'] for note in report['notes']
    ), 'An offset that starts at zero does not belong to the notes for terms held at zero'
    assert not any(
        'offset' in hint.lower()
        for hint in report.get('hints', [])
        if hint.startswith('Held at 0')
    ), 'The text report also leaves the bank offset out of the terms held at zero'


def test_an_offset_that_does_not_converge_is_held_and_the_step_says_why(tmp_path):
    name = 'angle-not-ended'
    case = OFFSET_CASES[name]
    project = load(tmp_path, name)
    zero = paths(name)['zero']
    report = project.fit_sequence(givens={'subset': [zero]})
    assert (report['status'], report['project_restored']) == ('handed_back', True), (
        'The run returns the project when the only requested fit does not converge'
    )
    first = report['stages'][0]
    assert first['tried'] == [zero] and first['reason'] == 'not_converged:max_iterations', (
        'The offset was tried alone and reached the iteration limit'
    )
    assert [(row['path'], row['value']) for row in report['held']] == [
        (zero, case.start['zero'])
    ], 'The failed direction is held at its authored starting value'
    assert report['held'][0]['rule'] in {'max_iterations', 'too_many_iterations'}, (
        'The held list preserves the iteration limit after a retry with nothing to fit'
    )
    assert report['steps'][0]['reason'] == 'Stopped at the iteration limit', (
        'The step names why the offset fit was taken back'
    )
    assert not project.experiments[0].instrument.calib_twotheta_offset.free, (
        'The unfitted offset is fixed in the returned project'
    )


def test_a_failed_joint_fit_retries_each_left_out_offset_alone(tmp_path):
    project = load(tmp_path, 'joint-offset-retry')
    offsets = {GOOD_OFFSET, TROUBLED_OFFSET}
    report = project.fit_sequence(givens={'subset': [GOOD_ADP, *sorted(offsets)]})
    first = report['stages'][0]
    assert report['fitting_mode'] == 'joint' and (
        first['status'],
        first['reason'],
        set(first['tried']),
    ) == ('undone', 'not_converged:max_iterations', offsets | {GOOD_ADP}), (
        'The joint attempt fits both offsets together and runs out of iterations'
    )
    retries = [
        stage
        for stage in report['stages']
        if stage['name'] == 'weak_terms' and offsets.intersection(stage['tried'])
    ]
    assert sorted(sorted(offsets.intersection(stage['tried'])) for stage in retries) == [
        [GOOD_OFFSET],
        [TROUBLED_OFFSET],
    ], 'At the close each offset gets exactly one retry without the other offset'
    assert report['status'] == 'completed' and {row['path'] for row in report['parameters']} == {
        GOOD_ADP,
        GOOD_OFFSET,
    }, 'The good bank retains its offset and the other bank holds the one it cannot fit'
    offset = project.experiments['good'].instrument.calib_twotheta_offset
    values, uncertainties, _ = JOINT_GOOD.best()
    assert offset.free and offset.value == pytest.approx(
        values['zero'], abs=0.5 * uncertainties['zero']
    ), 'The recovered offset agrees with the independent fit of the good bank'
    assert [(row['path'], row['value']) for row in report['held'] if row['path'] in offsets] == [
        (TROUBLED_OFFSET, OFFSET_CASES['angle-not-ended'].start['zero'])
    ], 'The offset whose own retry cannot converge stays at its starting value'


def test_a_converged_joint_fit_needs_no_late_offset_attempt(tmp_path):
    project = load(tmp_path, 'joint-convergent')
    selected = {GOOD_ADP, GOOD_OFFSET, TROUBLED_OFFSET}
    report = project.fit_sequence(givens={'subset': sorted(selected)})
    assert (
        report['status'] == 'completed'
        and {row['path'] for row in report['parameters']} == selected
        and not report['held']
    ), 'The joint result retains both bank offsets'
    assert [row['stage'] for row in report['fits']] == ['first_fit'], (
        'An accepted joint fit with both offsets has no second solver attempt'
    )


def test_a_weak_shift_of_one_special_reflection_is_still_held(tmp_path):
    name = 'time-special-shift'
    case = OFFSET_CASES[name]
    values, uncertainties, _ = case.best()
    assert 0 < values['shift'] < 2 * uncertainties['shift'], (
        'The independently made pattern has a nonzero reflection shift below two uncertainties'
    )
    project = load(tmp_path, name)
    shift = 'experiment.special_reflections[1].calib_d_to_tof_offset'
    level = 'experiment.background[1].coef'
    report = project.fit_sequence(givens={'subset': [shift, level]})
    assert report['status'] == 'completed' and [row['path'] for row in report['parameters']] == [
        level
    ], 'The weak shift drops out, leaving the measured background'
    (held,) = report['held']
    assert (held['path'], held['rule'], held['value']) == (
        shift,
        'undetermined',
        case.start['shift'],
    ), 'The per-reflection rule holds the explicitly selected shift at zero'
    assert held['fitted'] == pytest.approx(values['shift'], abs=0.05 * uncertainties['shift']), (
        'The trial before the hold gives the independently computed shift'
    )
    assert held['fitted_su'] == pytest.approx(uncertainties['shift'], rel=0.05), (
        'The trial gives the expected uncertainty of that shift'
    )
    assert any(
        note['title'] == 'Held at 0' and shift in note['paths'] for note in report['notes']
    ), 'A weak special-reflection shift still belongs to the terms held at zero'


def test_a_shape_term_below_two_uncertainties_is_still_held(tmp_path):
    name = 'angle-weak-shape'
    case = OFFSET_CASES[name]
    values, uncertainties, _ = case.best()
    assert 0 < values['x'] < 2 * uncertainties['x'], (
        'The independently made pattern has a nonzero Lorentzian width below two uncertainties'
    )
    project = load(tmp_path, name)
    zero, width = (paths(name)[term] for term in ('zero', 'x'))
    report = project.fit_sequence(givens={'subset': [zero, width]})
    assert report['status'] == 'completed' and [row['path'] for row in report['parameters']] == [
        zero
    ], 'The offset stays in the fit and the weak part of the shape drops out'
    assert [(row['path'], row['rule'], row['value']) for row in report['held']] == [
        (width, 'undetermined', case.start['x'])
    ], 'The report accounts for the weak width and holds it at zero'
    term = project.experiments[0].instrument_profile.broad_lorentz_x
    assert not term.free and term.value == case.start['x'], (
        'The optional width remains fixed at zero in the project'
    )


def test_a_rise_the_pattern_needs_stays_fitted(tmp_path):
    name = 'rise-other'
    case = CASES[name]
    values, uncertainties, total = best(name)
    _, _, held = best(name, case.term)
    assert held > 1.02 * total, 'The start value makes the fit over 2 percent worse'
    report = fitted(tmp_path, name)
    rise, _ = value_of(report, name, case.term)
    assert rise == pytest.approx(values[case.term], abs=uncertainties[case.term] / 2), (
        'The rise is that of the best fit'
    )
    assert abs(rise - case.truth[case.term]) < 3 * uncertainties[case.term], 'It is the true one'
    cell, _ = value_of(report, name, 'a')
    assert abs(cell - case.truth['a']) < 3 * uncertainties['a'], 'The cell is the true one'
    assert report['weighted_sum_of_squares'] <= 1.01 * total, 'The end is the best fit'


def test_a_start_value_that_makes_the_cell_wrong_is_not_put_back(tmp_path):
    name = 'rise-lower'
    case = CASES[name]
    values, uncertainties, total = best(name)
    wrong, wrong_su, held = best(name, case.term)
    assert held < 1.02 * total, 'The start value makes the fit less than 2 percent worse'
    assert abs(wrong['a'] - case.truth['a']) > 10 * wrong_su['a'], 'The cell is far wrong with it'
    away = abs(values[case.term] - case.start[case.term]) / uncertainties[case.term]
    assert away > 4, 'The best fit is clearly away from the start value'
    report = fitted(tmp_path, name)
    cell, su = value_of(report, name, 'a')
    assert abs(cell - case.truth['a']) < 3 * su, 'The cell is the true one'
    assert report['weighted_sum_of_squares'] <= 1.001 * total, 'The end is the best fit'


def test_a_wrong_width_is_fitted_and_not_put_back(tmp_path):
    name = 'rise-known-wide'
    case = CASES[name]
    values, uncertainties, _ = best(name)
    report = fitted(tmp_path, name)
    for term in ('sigma_0', 'sigma_1', 'sigma_2'):
        width, _ = value_of(report, name, term)
        assert width == pytest.approx(values[term], abs=uncertainties[term] / 2), (
            f'{term} is that of the best fit'
        )
        assert abs(width - case.start[term]) > 5 * uncertainties[term], 'It left its start'


@pytest.mark.parametrize('example', NEUTRON_TIME)
def test_a_time_of_flight_example_fits_its_cell_and_profile(tmp_path, example):
    shutil.copytree(EXAMPLES / example / 'project', tmp_path / 'plain')
    plain = edi.Project.load(str(tmp_path / 'plain'))
    assert plain.analysis.fit(verbosity='off').converged, 'The shipped ordinary fit converges'
    shutil.copytree(EXAMPLES / example / 'project', tmp_path / 'project')
    project = edi.Project.load(str(tmp_path / 'project'))
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'Auto fit has a result'
    assert cells_of(project) & cells_of(plain), 'Both fits determine a common cell length'
    terms = profile_terms(report)
    assert terms, 'Terms of the profile are fitted'
    assert without_use(terms) == [], 'No optional shape term below one uncertainty is fitted'
    assert [path for path, sure in terms.items() if sure < 2 and not named(report, path)] == [], (
        'A shape term below two uncertainties is named'
    )
