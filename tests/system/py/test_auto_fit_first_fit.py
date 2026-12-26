# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit begins with one fit of everything the user marked (ADR-0171, rule 32).

The expected values of the small cases come from linear least squares in the fixture. For the
shipped examples the reference is the plain fit of the same parameters.
"""

import shutil
from pathlib import Path

import edi
import numpy as np
import pytest

from tests.fixtures.assistant_sequence.after_first_fit import check_what_follows
from tests.fixtures.assistant_sequence.first_fit_cases import (
    CASES,
    best,
    correlation,
    project_files,
    start_sum,
    term,
)
from tests.fixtures.assistant_sequence.sequence_rule_projects import write_files

AS_GOOD = 4  # what a held term may cost, in units of the reduced chi-square
STRONG = 0.99  # a correlation above it is that of a pair
DETERMINED = 2  # uncertainties a value is away from zero
EXAMPLES = Path(__file__).parents[3] / 'docs/user/cli'
KEPT = ('pd-neut-cwl_lbco-hrpt', 'pd-neut-tof_si-sepd')


def small(folder, name):
    write_files(folder / name, project_files(name))
    return edi.Project.load(str(folder / name))


def example(folder, name):
    shutil.copytree(EXAMPLES / name / 'project', folder / name)
    return edi.Project.load(str(folder / name))


def state_of(project):
    return [(p.value, p.uncertainty, p.free) for p in project.parameters]


def files_of(folder):
    return {path: path.read_bytes() for path in folder.rglob('*') if path.is_file()}


def check_end(project, report, name, held):
    values, _, total, _ = best(name, held)
    assert report['status'] == 'completed', 'The run ends with a result'
    check_what_follows(report)
    assert {row['path']: (row['rule'], row['value']) for row in report['held']} == {
        term(number): ('undetermined', CASES[name][1][number - 1]) for number in held
    }, 'Only these terms are held, where the project had them'
    assert [p.intensity.value for p in project.experiments[0].background] == pytest.approx(
        values, rel=1e-6
    ), 'The project ends at the least squares fit of the other terms'
    assert report['weighted_sum_of_squares'] == pytest.approx(total, rel=1e-6), (
        'The report gives the sum of squares of that fit'
    )


@pytest.mark.parametrize('name', KEPT)
@pytest.mark.parametrize('chosen', ['marked', 'named'])
def test_a_good_first_fit_ends_where_the_plain_fit_ends(tmp_path, name, chosen):
    project = example(tmp_path / 'auto', name)
    givens = {}
    if chosen == 'named':
        asked = example(tmp_path / 'asked', name).fit_sequence()
        givens = {'subset': asked['stages'][0]['tried']}
        for parameter in project.free_parameters:
            parameter.free = False
    report = project.fit_sequence(givens=givens)
    assert report['status'] == 'completed', 'The run ends with a result'
    check_what_follows(report)
    row = report['stages'][0]
    assert (row['status'], row['retry_removed']) == ('accepted', []) and not report['held'], (
        'One fit of everything is good, and nothing is held'
    )

    plain = example(tmp_path / 'plain', name)
    # Auto fit places the background once and then fits it with the rest. The plain fit of an
    # automatic background would place it again and keep it out of the fit.
    for own, other in zip(plain.experiments, project.experiments, strict=True):
        own.background_estimate.mode = 'manual'
        for mine, placed in zip(own.background, other.background, strict=True):
            mine.position = placed.position
    result = plain.analysis.fit(verbosity='off')
    assert report['n_free'] == len(result.values), 'Both fit the same number of parameters'
    assert report['reduced_chi_square'] == pytest.approx(result.reduced_chi_square, rel=1e-5), (
        'The first fit ends as low as the plain fit of the same parameters'
    )
    for row in report['parameters']:
        assert abs(row['value'] - result.values[row['path']]) < 0.05 * row['su'], (
            f'{row["path"]} ends at the value of the plain fit'
        )


@pytest.mark.parametrize('name', ['told', 'order', 'cleared', 'pair-spare'])
def test_a_background_point_is_never_held_for_being_uncertain(tmp_path, name):
    # Only a term that a model may do without is asked. A background needs each of its points.
    values, uncertainties, _, _ = best(name)
    if name == 'pair-spare':
        assert abs(correlation(name)) > STRONG, 'The two inner points are a strong pair'
    else:
        assert np.any(np.abs(values) < DETERMINED * uncertainties), 'A point is uncertain'
    project = small(tmp_path, name)
    report = project.fit_sequence()
    check_end(project, report, name, ())
    if name == 'pair-spare':
        check_pair(report, name)


def check_pair(report, name):
    pairs = [row['pair'] for row in report['stages'] if row['pair']]
    assert any(
        {pair['first'], pair['second']} == {term(2), term(3)}
        and pair['r'] == pytest.approx(correlation(name), abs=1e-4)
        for pair in pairs
    ), 'The report names the pair and how strongly it is correlated'


def test_a_correlated_pair_that_the_data_need_stays_free(tmp_path):
    values, uncertainties, total, reduced = best('pair-needed')
    assert abs(correlation('pair-needed')) > STRONG, 'The two inner terms are a strong pair'
    assert np.all(values[1:3] > DETERMINED * uncertainties[1:3]), 'Each of them is well determined'
    for number in (2, 3):
        assert best('pair-needed', (number,))[2] - total > 10 * AS_GOOD * reduced, (
            'Holding either where the project has it makes the fit far worse'
        )
    project = small(tmp_path, 'pair-needed')
    report = project.fit_sequence()
    check_end(project, report, 'pair-needed', ())
    check_pair(report, 'pair-needed')


@pytest.mark.parametrize('name', ['told', 'order'])
def test_the_first_fit_tells_its_start_and_every_iteration(tmp_path, name):
    seen = []
    report = small(tmp_path, name).fit_sequence(
        on_iteration=lambda record: seen.append((record.iteration, record.reduced_chi_square))
    )
    begins = [i for i, (iteration, _) in enumerate(seen) if iteration == 1]
    counted = [b - a for a, b in zip(begins, [*begins[1:], len(seen)], strict=True)]
    fits = [fit['iterations'] for fit in report['fits'] if fit['iterations']]
    assert counted == fits, 'Each iteration of each fit is told once'
    assert seen[-1][0] == counted[-1], 'They are counted from one'
    assert any(
        value == pytest.approx(report['reduced_chi_square'], rel=1e-6) for _, value in seen
    ), 'The chi-square of the result is among them'
    row = report['stages'][0]
    points, start = start_sum(name)
    assert row['chi_square_before'] == pytest.approx(start / (points - report['n_free'])), (
        "The row begins with the chi-square of the project's own values"
    )


@pytest.mark.parametrize('after', [1, 3])
def test_stop_in_the_first_fit_leaves_the_project_as_it_was(tmp_path, after):
    project = example(tmp_path, KEPT[0])
    values, files = state_of(project), files_of(tmp_path)
    seen = []
    report = project.fit_sequence(
        on_iteration=lambda _: seen.append(1), should_cancel=lambda: len(seen) >= after
    )
    assert report['status'] == 'cancelled' and report['project_restored'], (
        'The run ends as stopped'
    )
    assert [row['name'] for row in report['stages']] == ['first_fit'] and len(seen) >= after, (
        'It was stopped in the first fit'
    )
    assert state_of(project) == values, 'Values, uncertainties and free marks are as before'
    assert files_of(tmp_path) == files, 'The files are as before'


def test_marks_that_the_project_cannot_fit_choose_nothing(tmp_path):
    # Le Bail takes the intensities from the pattern, so no atom has a say in it.
    name = 'pd-neut-cwl_lbco-hrpt_le-bail'
    example(tmp_path, name)
    (bank,) = (tmp_path / name / 'experiments').glob('*.edi')
    bank.write_text(bank.read_text(encoding='utf-8').replace('()', ''), encoding='utf-8')
    (structure,) = (tmp_path / name / 'structures').glob('*.edi')
    text = structure.read_text(encoding='utf-8')
    assert text.count('3.88()') == 1 and '0.5()' in text, 'The cell and the atoms are marked'
    structure.write_text(text.replace('3.88()', '3.88'), encoding='utf-8')
    project = edi.Project.load(str(tmp_path / name))
    assert not list(project.free_parameters), 'None of the marks left can be fitted'
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'Auto fit chooses by itself'
    assert 'first_fit' not in [row['name'] for row in report['stages']], (
        'There is no first fit of a selection that has nothing to fit'
    )
    assert report['n_free'] > 0, 'It fits what the pattern can tell'
