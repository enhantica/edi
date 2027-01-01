# SPDX-License-Identifier: BSD-3-Clause
"""The matrix judge reads the groups of the standard fit and what follows them (ADR-0124)."""

from __future__ import annotations

import importlib.util
from pathlib import Path

import pytest

from tools.testing.project_fixtures import FIXTURES

ROOT = Path(__file__).resolve().parents[1]
CASE = 'pd-neut-cwl_lbco-hrpt'
CELL = 'structure.cell.length_a'
X = 'experiment.instrument_profile.broad_lorentz_x'
ADP = 'structure.atom_sites[Co].adp_iso'


@pytest.fixture(scope='module')
def matrix():
    spec = importlib.util.spec_from_file_location('matrix', ROOT / 'tools/assistant_matrix.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    module.CASES = ROOT / FIXTURES
    return module


def _row(name, tried=(CELL,), **changes):
    row = {'name': name, 'scope': '', 'tried': list(tried), 'accepted': list(tried)}
    row |= {'status': 'accepted', 'reason': '', 'retry_removed': [], 'iterations': 3}
    row |= {'stopping_rule': 'chi_square_change', 'chi_square_after': 2.0}
    if name.startswith('profile.'):
        row['intensities'] = 'structure'
    return row | changes


def _undone(name, **changes):
    return _row(name, accepted=[], status='undone', reason='objective_rose', **changes)


def _report(*rows, **changes):
    fits = [
        {'stage': row['name'], 'scope': '', 'kind': 'first', 'iterations': row['iterations']}
        | {'stage_index': place}
        for place, row in enumerate(rows)
        if row['status'] != 'skipped' and row['stopping_rule']
    ]
    last = [row['status'] for row in rows if row['name'] in {'first_fit', 'everything'}]
    reason = 'everything' if last[-1:] == ['accepted'] else 'groups'
    report = {'status': 'completed', 'project_restored': False, 'reduced_chi_square': 2.0}
    return (
        report
        | {'reason': reason, 'parameters': []}
        | {'stages': list(rows), 'fits': fits, 'held': [], 'warnings': []}
        | changes
    )


GROUPS = ['profile.cell', 'profile.shape', 'structure.scale', 'structure.displacements']


def test_the_groups_then_everything_pass(matrix):
    rows = [_row(name) for name in [*GROUPS, 'everything', 'weak_terms']]
    assert matrix.sequence_problems(CASE, _report(*rows)) == []


@pytest.mark.parametrize(
    ('names', 'said'),
    [
        (['structure.scale', 'everything', 'profile.cell'], None),  # given back one by one
        (['structure.scale', 'profile.cell'], 'without a fit of everything'),
        (['profile.scale'], 'unknown group'),
        (['profile.cell', 'first_fit'], 'not the first row'),
        (['first_fit', 'profile.cell'], 'groups follow'),
        (['effect.absorption', 'structure.scale'], 'before the last group'),
        (['everything', *['profile.shape', 'profile.cell'] * 5], 'order'),
    ],
)
def test_the_order_of_the_rows(matrix, names, said):
    problem = matrix.group_order_problem([_row(name) for name in names])
    assert problem is None if said is None else said in problem


def test_a_failed_first_fit_is_followed_by_the_groups(matrix):
    rows = [_undone('first_fit'), *(_row(name) for name in GROUPS)]
    assert matrix.sequence_problems(CASE, _report(*rows, reason='ticked_groups')) == []


def test_ticked_groups_do_not_say_that_everything_was_fitted(matrix):
    rows = [_undone('first_fit'), *(_row(name) for name in GROUPS)]
    problems = matrix.sequence_problems(CASE, _report(*rows, reason='everything'))
    assert any('reason everything' in problem for problem in problems)


@pytest.mark.parametrize('kept', [True, False])
def test_everything_from_the_start_can_follow_the_last_questions(matrix, kept):
    rows = [_row(name) for name in [*GROUPS, 'everything', 'weak_terms']]
    rows.append(_row('everything', part=2) if kept else _undone('everything', part=2))
    assert matrix.sequence_problems(CASE, _report(*rows, reason='everything')) == []


def test_a_replaced_row_had_fitted_what_a_later_one_holds(matrix):
    replaced = {'status': 'undone', 'reason': 'higher_end', 'accepted': []}
    rows = [_row(name, **replaced) for name in [*GROUPS, 'everything']]
    rows += [
        _row('weak_terms', tried=[], retry_removed=[CELL], **replaced),
        _row('everything', part=2),
    ]
    assert matrix.sequence_problems(CASE, _report(*rows, reason='everything')) == []


def test_everything_undone_gives_the_groups_back_one_by_one(matrix):
    rows = [_row(name) for name in GROUPS]
    rows += [_undone('everything'), _row('profile.cell'), _row('profile.shape')]
    assert matrix.sequence_problems(CASE, _report(*rows, reason='groups')) == []


@pytest.mark.parametrize(
    ('changes', 'said'),
    [
        ({'accepted': [CELL, X]}, 'did not try'),
        ({'status': 'undone'}, 'did not try'),
        ({'retry_removed': [CELL]}, 'kept a parameter it held'),
        ({'pair': {'r': 1.5}}, 'invalid correlation'),
        ({'pair': {'r': 0.999}}, None),
        ({'stopping_rule': ''}, 'no valid accepted fit'),
        ({'status': 'reduced'}, 'holds nothing'),
        ({'status': 'undone', 'accepted': []}, 'without a reason'),
        ({'status': 'finished'}, 'invalid outcome'),
        ({'intensities': ''}, 'whose intensities'),
        ({'stopping_rule': '', 'gain': 2.0}, 'without its reason'),
        ({'stopping_rule': '', 'gain': 40.0}, None),
        ({'stopping_rule': '', 'reason': 'engine_refusal: no width'}, None),
    ],
)
def test_each_row_on_its_own(matrix, changes, said):
    problem = matrix.row_problem(_row('profile.cell', **changes))
    assert problem is None if said is None else said in problem


def test_a_held_parameter_is_listed_or_freed_again(matrix):
    group = _row('profile.shape', [X], accepted=[], status='reduced', retry_removed=[X])
    report = _report(group, _row('everything', [CELL]))
    assert X in matrix.held_problem(CASE, report)
    assert matrix.held_problem(CASE, report | {'held': [{'path': X}]}) is None
    assert matrix.held_problem(CASE, _report(group, _row('everything', [X]))) is None
    # What an undone group held is history.
    assert matrix.held_problem(CASE, _report(_undone('profile.shape', retry_removed=[X]))) is None


def test_a_shared_copy_is_freed_again_with_the_parameter_it_shares(matrix):
    case = 'sc-neut-tof_taurine-senju'
    first, copy = (f'experiments[senju_{n}].extinction.coefficient_11' for n in (1, 2))
    other = 'experiments[senju_2].extinction.coefficient_22'
    held = _row('structure.effects', [ADP], status='reduced', retry_removed=[copy])
    assert matrix.held_problem(case, _report(held, _row('everything', [first]))) is None
    held['retry_removed'] = [other]
    assert other in matrix.held_problem(case, _report(held, _row('everything', [first])))


def test_a_negative_displacement_is_said(matrix):
    row = _row('everything')
    warning = {'kind': 'negative_adp_iso', 'atoms': ['Co'], 'message': 'below zero', 'value': -1}
    said = _report(row, status='not_physical', warnings=[warning])
    assert matrix.sequence_problems(CASE, said) == []
    assert matrix.sequence_problems(CASE, _report(row, status='not_physical'))
    assert matrix.sequence_problems(CASE, _report(row, warnings=[warning]))
    assert matrix.sequence_problems(CASE, said | {'warnings': [warning | {'atoms': []}]})


def test_the_listed_fits_are_those_of_the_rows(matrix):
    rows = [_row(name) for name in GROUPS]
    problem = lambda report: matrix.indexed_fits_problem(report['stages'], report['fits'])  # noqa: E731
    assert problem(_report(*rows)) is None
    report = _report(*rows)
    report['fits'].reverse()
    assert 'order' in problem(report)
    report = _report(*rows[:-1], _row(GROUPS[-1], iterations=0))
    report['fits'].pop()
    assert 'no fit listed' in problem(report)
    report = _report(*rows)
    report['fits'][0]['iterations'] = 1
    assert 'not those' in problem(report)
    for change in ({'kind': 'cell'}, {'scope': 'bank2'}):
        report = _report(*rows)
        report['fits'][0] |= change
        assert 'wrong kind or dataset' in problem(report)
    # A row that never came to a fit lists none.
    same = _row('weak_terms', (), status='skipped', reason='same_selection', iterations=0)
    assert problem(_report(*rows, same)) is None


@pytest.mark.parametrize('reason', ['too_many_iterations', 'not_converged:max_iterations'])
def test_a_term_can_stay_fitted_where_the_iterations_ran_out(matrix, reason):
    row = _row('weak_terms', reason=reason, stopping_rule='', iterations=0)
    assert matrix.kept_without_fit(row)
    assert not matrix.kept_without_fit(row | {'reason': 'objective_rose'})


def test_a_stopped_second_attempt_can_go_on(matrix):
    first, scale = _row('first_fit'), _row('structure.scale')
    stopped = _undone('first_fit', part=2) | {'reason': 'too_many_iterations'}
    on = _row('first_fit', part=2)
    problem = lambda *rows: matrix.second_attempt_problem({'stages': list(rows)})  # noqa: E731
    assert problem(first, scale, stopped, on) is None
    assert 'follow the scales' in problem(first, scale, stopped | {'reason': 'objective_rose'}, on)
    assert 'follow the scales' in problem(first, stopped, on)


def test_a_row_that_was_taken_back_keeps_its_own_reason(matrix):
    row = _row('weak_terms', reason='too_many_iterations; higher_end', status='undone')
    row |= {'stopping_rule': '', 'iterations': 0}
    assert matrix.kept_without_fit(row)
    assert not matrix.kept_without_fit(row | {'reason': 'too_many_iterations'})
