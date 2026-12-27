# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit says where terms of the profile make the cell uncertain (ADR-0171).

A term of the profile or an offset may move the peaks almost as a cell length does. Fitted
together with the cell it makes the cell far less certain. Auto fit keeps the best fit and warns:
which cell length, which terms, and the length once more with these at the values the project
started with. The patterns and their best fits come from textbook formulas (tests/fixtures).
"""

import re
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.sequence_rule_projects import write_files
from tests.fixtures.auto_fit_cell.examples import (
    EXAMPLES,
    cells_of,
    named,
    not_warned,
    profile_terms,
    uncertain_cells,
    without_use,
)
from tests.fixtures.auto_fit_cell.projects import (
    CASES,
    LESS_CERTAIN,
    best,
    blurring,
    paths,
    profile_of,
    project_files,
)

BLURRED = [name for name in CASES if name != 'offset-below']
NEUTRON_TIME = ['pd-neut-tof_cecoal-polaris', 'pd-neut-tof_si-sepd']
UNCERTAIN = 'The cell is uncertain: '
# As in 5.43030(29): the value and its uncertainty in the last digits.
NUMBER = r'(\d+\.\d+)\((\d+)\)'


def fitted(folder, name):
    write_files(folder / name, project_files(name))
    project = edi.Project.load(str(folder / name))
    report = project.fit_sequence()
    assert (report['status'], report['project_restored']) == ('completed', False), 'It is a result'
    return report


def put_back(report, name):
    """Return the terms of the profile that the report does not fit."""
    still = {row['path'] for row in report['parameters']}
    return [term for term in profile_of(name) if paths(name)[term] not in still]


def written(text):
    """Return each number with an uncertainty in the text: value, uncertainty, last digit."""
    found = []
    for value, uncertainty in re.findall(NUMBER, text):
        digit = 10.0 ** -len(value.partition('.')[2])
        found.append((float(value), int(uncertainty) * digit, digit))
    return found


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


@pytest.mark.parametrize('name', BLURRED)
def test_the_report_gives_the_uncertain_cell_and_what_blurs_it(tmp_path, name):
    case = CASES[name]
    report = fitted(tmp_path, name)
    held = put_back(report, name)
    times, terms = blurring(name, *held)
    assert times > LESS_CERTAIN, 'The terms of the profile blur the cell'
    blurred = report['blurred_cell']
    (length,) = blurred['lengths']
    assert length['path'] == paths(name)['a'], 'The one cell length is named'
    assert length['times_less_certain'] == pytest.approx(times, rel=0.05), (
        'It says how many times less certain the length is'
    )
    asked = {paths(name)[term]: case.start[term] for term in terms}
    assert set(length['terms']) == asked.keys(), 'The terms that blur the length are named'
    assert {row['path']: row['start'] for row in blurred['terms']} == asked, (
        'Each is given with its start value'
    )
    for row in [length, *blurred['terms']]:
        (end,) = [found for found in report['parameters'] if found['path'] == row['path']]
        assert (row['value'], row['su']) == (end['value'], end['su']), (
            'The value is that of the end'
        )
    assert blurred['reduced_chi_square'] == report['reduced_chi_square'], 'So is chi-square'


@pytest.mark.parametrize('name', BLURRED)
def test_the_uncertain_cell_is_given_with_the_terms_at_their_start_values_too(tmp_path, name):
    report = fitted(tmp_path, name)
    held = put_back(report, name)
    terms = blurring(name, *held)[1]
    values, uncertainties, total = best(name, *held, *terms)
    free = report['n_free'] - len(terms)
    blurred = report['blurred_cell']
    (length,) = blurred['lengths']
    assert length['value_at_start'] == pytest.approx(values['a'], abs=uncertainties['a'] / 2), (
        'The other length is that of the fit with these terms at their start values'
    )
    assert length['su_at_start'] == pytest.approx(uncertainties['a'], rel=0.1), (
        'So is its uncertainty'
    )
    assert blurred['reduced_chi_square_at_start'] == pytest.approx(
        total / (report['n_points'] - free), rel=0.01
    ), 'And so is chi-square'


@pytest.mark.parametrize('name', BLURRED)
def test_one_sentence_gives_the_uncertain_cell(tmp_path, name):
    report = fitted(tmp_path, name)
    held = put_back(report, name)
    terms = blurring(name, *held)[1]
    _, before, total = best(name, *held)
    _, after, at_start = best(name, *held, *terms)
    (said,) = [text for text in report['hints'] if text.startswith(UNCERTAIN)]
    assert said in report['table'], 'The text of the run has it too'
    short = {paths(name)[term].rpartition('.')[2] for term in terms}
    profile = {paths(name)[term].rpartition('.')[2] for term in profile_of(name)}
    assert {term for term in profile if term in said} == short, 'It names the terms, no others'
    (length,) = report['blurred_cell']['lengths']
    asked = [(length['value'], length['su'])]
    # The other length helps only where it costs little and is the more certain one.
    if at_start <= 1.02 * total and after['a'] < before['a']:
        asked.append((length['value_at_start'], length['su_at_start']))
        assert 'at their start values' in said or 'at its start value' in said, (
            'It says what the second length was fitted with'
        )
    else:
        assert 'as fitted together with' in said, 'It gives no other length'
    found = written(said)
    assert len(found) == len(asked), 'It gives the length as fitted, and the other where it helps'
    for (value, uncertainty), (read, read_su, digit) in zip(asked, found, strict=True):
        assert read == pytest.approx(value, abs=0.51 * digit), 'The length is that of the report'
        assert read_su == pytest.approx(uncertainty, abs=1.01 * digit), 'So is its uncertainty'


def test_a_certain_cell_has_no_warning(tmp_path):
    name = 'offset-below'
    report = fitted(tmp_path, name)
    times, terms = blurring(name, *put_back(report, name))
    assert (times < LESS_CERTAIN, terms) == (True, []), 'The terms that are fitted blur nothing'
    assert report.get('blurred_cell') is None, 'The report has no uncertain cell'
    assert not any(UNCERTAIN in text for text in report['hints']), 'And no sentence about one'
    assert UNCERTAIN not in report['table'], 'Nor has the text of the run'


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
def test_an_example_warns_where_its_cell_is_uncertain(tmp_path, example):
    ends = {}
    for way in ('plain', 'auto'):
        shutil.copytree(EXAMPLES / example / 'project', tmp_path / way)
        project = edi.Project.load(str(tmp_path / way))
        if way == 'plain':
            assert project.analysis.fit(verbosity='off').converged, 'The shipped fit works'
        else:
            for parameter in project.free_parameters:
                parameter.free = False
            report = project.fit_sequence()
            assert report['status'] == 'completed', 'Auto fit has a result'
        ends[way] = cells_of(project)
    assert ends['auto'].keys() & ends['plain'].keys(), 'Both fit the cell'
    assert not_warned(report, uncertain_cells(ends['plain'], ends['auto'])) == {}, (
        'A length over twice as uncertain as in the plain fit is in the warning'
    )
    terms = profile_terms(report)
    assert terms, 'Terms of the profile are fitted'
    assert without_use(terms) == [], 'No term below one uncertainty that can be zero is fitted'
    assert [path for path, sure in terms.items() if sure < 2 and not named(report, path)] == [], (
        'One below two uncertainties is named'
    )
