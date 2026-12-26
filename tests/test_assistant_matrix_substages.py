# SPDX-License-Identifier: BSD-3-Clause
"""The matrix judge reads the standard fit's one-term rows and its closing fits."""

from __future__ import annotations

import importlib.util
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
CASE = 'pd-neut-cwl_lbco-hrpt'
PEAK = 'experiment.peak_profile.'


@pytest.fixture(scope='module')
def matrix():
    spec = importlib.util.spec_from_file_location('matrix', ROOT / 'tools/assistant_matrix.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _row(name, tried=(), **changes):
    row = {'name': name, 'scope': '', 'tried': list(tried), 'accepted': list(tried)}
    row |= {'status': 'accepted', 'reason': '', 'retry_removed': [], 'iterations': 3}
    return row | changes


def _report(matrix, shape, **changes):
    stages = []
    for name, _scope in matrix.planned_stages(CASE, 'powder_cw'):
        if name == 'asymmetry_release':
            continue
        if name == 'profile':
            stages += [_row('profile', tried) for tried in shape]
        else:
            stages.append(
                _row(name, [f'experiment.{name}.value']) if name != 'asymmetry' else _row(name)
            )
    terminal = [_row('plateau')]
    report = {'status': 'completed', 'reason': 'plateau', 'family': 'powder_cw', 'stages': stages}
    report['fits_indexed'] = True
    report |= {'terminal_trials': terminal, 'relations': [], 'one_fit': None}
    report |= changes
    # The one fit runs after the closing fits. Its refit and the trials of the end follow it.
    trials = report['terminal_trials']
    after = next((i for i, r in enumerate(trials) if r['name'] == 'refit' or 'gain' in r), None)
    after = len(trials) if after is None else after
    rows = report['stages'] + trials[:after]
    rows += [{**report['one_fit'], 'name': 'one_fit', 'scope': ''}] if report['one_fit'] else []
    rows += trials[after:]
    report['fits'] = [
        {'stage': r['name'], 'scope': r['scope'], 'kind': 'first', 'iterations': r['iterations']}
        | {'stage_index': place}
        for place, r in enumerate(rows)
    ]
    return report


GAUSS = [PEAK + 'broad_gauss_u', PEAK + 'broad_gauss_v', PEAK + 'broad_gauss_w']
X, Y = [PEAK + 'broad_lorentz_x'], [PEAK + 'broad_lorentz_y']


@pytest.mark.parametrize(
    ('shape', 'valid'),
    [
        ([GAUSS, X, Y], True),
        ([GAUSS, Y], True),
        ([X, Y], True),
        ([GAUSS, Y, X], False),
        ([GAUSS, X, X], False),
        ([GAUSS, X + Y], False),
        ([GAUSS + X, Y], False),
        ([X, GAUSS], False),
        ([GAUSS, GAUSS], False),
    ],
)
def test_optional_terms_follow_the_width_one_a_row(matrix, shape, valid):
    report = _report(matrix, shape)
    assert matrix.stage_schedule_matches(CASE, report, report['stages'], completed=True) is valid


def test_size_and_strain_terms_close_one_a_row(matrix):
    strain = 'experiment.microstructure[lbco].strain_'
    for tried, valid in (
        ([['experiment.sample.offset'], [strain + 'lorentz'], [strain + 'gauss']], True),
        ([[strain + 'lorentz', strain + 'gauss'], ['experiment.sample.offset']], False),
        ([['experiment.sample.offset'], [strain + 'lorentz', strain + 'gauss']], False),
    ):
        report = _report(matrix, [GAUSS, X])
        report['stages'] += [_row('closing', row) for row in tried]
        assert (
            matrix.stage_schedule_matches(CASE, report, report['stages'], completed=True) is valid
        )


def test_the_refit_after_a_refused_one_fit_is_a_closing_fit(matrix):
    def matches(report):
        trials = report['terminal_trials']
        return matrix.terminal_trials_match(
            report['stages'], trials, completed=True, report=report
        )

    refused = {'status': 'rejected', 'reason': 'not_lower', 'tried': GAUSS, 'iterations': 4}
    trials = [_row('plateau'), _row('refit')]
    assert matches(_report(matrix, [GAUSS], terminal_trials=trials, one_fit=refused))
    kept = refused | {'status': 'accepted', 'reason': ''}
    assert not matches(_report(matrix, [GAUSS], terminal_trials=trials, one_fit=kept))
    assert not matches(_report(matrix, [GAUSS], terminal_trials=trials[::-1], one_fit=refused))


LOWERS = _row('reintroduction', X, gain=9.4)
REFUSED = _row('reintroduction', Y, status='rejected', accepted=[], reason='not_lower', gain=1.2)
TWICE = [_row('plateau'), _row('refit')]


@pytest.mark.parametrize(
    ('trials', 'valid'),
    [
        ([*TWICE, LOWERS], True),
        ([*TWICE, LOWERS, REFUSED, _row('refit')], True),
        ([*TWICE, REFUSED, LOWERS], True),
        # An undone last trial needs the refit, a kept one has none.
        ([*TWICE, LOWERS, REFUSED], False),
        ([*TWICE, LOWERS, _row('refit')], False),
        # The refit of the one fit comes first, and a refit frees nothing.
        ([_row('plateau'), LOWERS, _row('refit'), LOWERS], False),
        ([*TWICE, REFUSED, _row('refit', X)], False),
        # Only a held term is freed again, and only a trial says what it gained.
        ([*TWICE, _row('reintroduction', GAUSS[:1], gain=9.4)], False),
        ([*TWICE, REFUSED, _row('refit', gain=0)], False),
    ],
)
def test_the_held_terms_freed_at_the_end_follow_the_one_fit_in_order(matrix, trials, valid):
    refused = {'status': 'rejected', 'reason': 'not_lower', 'tried': GAUSS, 'iterations': 4}
    report = _report(matrix, [GAUSS, X, Y], terminal_trials=trials, one_fit=refused)
    for row in report['stages']:
        if row['tried'] in (X, Y):
            row.update(status='undone', accepted=[], retry_removed=row['tried'])
    matches = matrix.terminal_trials_match(report['stages'], trials, completed=True, report=report)
    assert matches is valid, 'The rows of the end are read in the order they ran'
    if valid:
        assert matrix.fits_problem(report) is None, 'Each listed fit belongs to its row'
        fits = report['fits']
        fits[-1], fits[-2] = fits[-2], fits[-1]
        assert matrix.fits_problem(report), 'The fits are listed in the order they ran'


def test_a_closing_fit_out_of_iterations_hands_back_the_kept_state(matrix):
    reason = 'not_converged:max_iterations'
    # Only a planned term is reintroduced; an optional one a stage held stays held.
    ended = _row('reintroduction', GAUSS[:1], status='rejected', accepted=[], reason=reason)
    report = _report(matrix, [GAUSS], terminal_trials=[ended], status='handed_back', reason=reason)
    report['stages'][2]['retry_removed'] = GAUSS[:1]
    assert matrix.exhausted_terminal(report)
    assert matrix.terminal_trials_match(report['stages'], [ended], completed=False, report=report)
    # A closing fit that goes on after it did not stop there.
    trials = [ended, _row('plateau')]
    later = _report(matrix, [GAUSS], terminal_trials=trials, status='handed_back', reason=reason)
    assert not matrix.terminal_trials_match(later['stages'], trials, completed=False, report=later)


def test_the_listed_fits_are_those_of_the_rows_in_order(matrix):
    report = _report(matrix, [GAUSS, X, Y])
    assert matrix.fits_problem(report) is None
    report['fits'][0], report['fits'][1] = report['fits'][1], report['fits'][0]
    assert matrix.fits_problem(report)
    report = _report(matrix, [GAUSS, X, Y])
    report['fits'].pop()
    assert matrix.fits_problem(report)


def test_each_fit_belongs_to_one_run_of_a_stage(matrix):
    # Two profile rows in a row: their counts cannot be traded between them.
    report = _report(matrix, [X, Y])
    first, second = (
        place for place, fit in enumerate(report['fits']) if fit['stage'] == 'profile'
    )
    report['stages'][first]['iterations'], report['stages'][second]['iterations'] = 5, 1
    report['fits'][first]['iterations'], report['fits'][second]['iterations'] = 5, 1
    assert matrix.fits_problem(report) is None
    report['fits'][first]['iterations'], report['fits'][second]['iterations'] = 1, 5
    assert matrix.fits_problem(report)
    # A fit that took no step, on a start already at its minimum, is still listed.
    report = _report(matrix, [GAUSS])
    report['stages'][0]['iterations'] = report['fits'][0]['iterations'] = 0
    assert matrix.fits_problem(report) is None
    report['fits'].pop(0)
    assert matrix.fits_problem(report)
    # A relation that could not be added ends its row before any Fit.
    report = _report(matrix, [GAUSS])
    report['stages'][0] |= {
        'status': 'rejected',
        'reason': 'fcj_relation_refused',
        'iterations': 0,
    }
    report['fits'].pop(0)
    assert matrix.fits_problem(report) is None


def test_a_hand_back_then_a_recovery_out_of_iterations_is_valid(matrix):
    # A stage hands back for its covariance; the one fit after it then uses up the iterations.
    reason = 'not_converged:max_iterations'
    one_fit = {'status': 'rejected', 'reason': reason, 'tried': GAUSS, 'iterations': 7}
    report = _report(matrix, [GAUSS], terminal_trials=[], one_fit=one_fit)
    report['stages'] = report['stages'][:3]
    report['stages'][-1] |= {
        'status': 'handed_back',
        'reason': 'missing_covariance',
        'accepted': [],
    }
    report |= {'status': 'handed_back', 'reason': reason, 'project_restored': False}
    report['reduced_chi_square'] = 1.5
    report['fits'] = report['fits'][:3] + [report['fits'][-1] | {'stage_index': 3}]
    assert matrix.exhausted_terminal(report)
    assert matrix.terminal_trials_match(report['stages'], [], completed=False, report=report)
    problems = matrix.sequence_problems(CASE, report)
    assert 'no completed fit or validated hand-back' not in problems
    assert 'the standard fit did not report its final trials' not in problems
    # The same hand-back with a reason no stage hands back for is not valid.
    report['stages'][-1]['reason'] = 'plateau'
    assert 'no completed fit or validated hand-back' in matrix.sequence_problems(CASE, report)


def test_a_refit_with_nothing_changed_is_listed_as_skipped(matrix):
    refused = {'status': 'rejected', 'reason': 'not_lower', 'tried': GAUSS, 'iterations': 4}
    same = _row('refit', status='skipped', reason='same_selection', iterations=0)
    report = _report(matrix, [GAUSS], terminal_trials=[_row('plateau'), same], one_fit=refused)
    assert matrix.terminal_trials_match(
        report['stages'], report['terminal_trials'], completed=True, report=report
    )
    assert matrix.fits_problem(report) == 'a skipped stage lists a fit'
    report['fits'].pop()
    assert matrix.fits_problem(report) is None
    # Skipped for any other reason, the refit is missing.
    report['terminal_trials'][-1]['reason'] = ''
    assert not matrix.terminal_trials_match(
        report['stages'], report['terminal_trials'], completed=True, report=report
    )


def test_only_a_kept_stages_planned_hold_is_reintroduced(matrix):
    report = _report(matrix, [GAUSS, X, Y])
    place = next(i for i, row in enumerate(report['stages']) if row['tried'] == X)
    names = lambda: matrix.closing_names(report['stages'], report['terminal_trials'], report)  # noqa: E731
    # An optional term a kept stage held stays held.
    report['stages'][place] |= {'status': 'reduced', 'retry_removed': X}
    assert names() == ['plateau']
    # A planned direction a kept stage held is tried again.
    report['stages'][place]['retry_removed'] = GAUSS[:1]
    assert names() == ['reintroduction', 'plateau']
    # An undone stage keeps its attempted removal as history; nothing is pending.
    report['stages'][place]['status'] = 'undone'
    assert names() == ['plateau']


def test_the_rows_own_pending_lists_decide_the_closing_fits(matrix):
    report = _report(matrix, [GAUSS, X, Y])
    for row in report['stages']:
        row['pending'] = []
    place = next(i for i, row in enumerate(report['stages']) if row['tried'] == X)
    names = lambda: matrix.closing_names(report['stages'], report['terminal_trials'], report)  # noqa: E731
    # The row's status no longer decides: an undone stage whose planned hold the engine keeps
    # for the closing fits is tried again, and a reduced one with nothing pending is not.
    report['stages'][place] |= {
        'status': 'undone',
        'retry_removed': GAUSS[:1],
        'pending': GAUSS[:1],
    }
    assert names() == ['reintroduction', 'plateau']
    report['stages'][place] |= {'status': 'reduced', 'pending': []}
    assert names() == ['plateau']
    # An undetermined optional term gets a closing fit of its own, after the plateau.
    report['stages'][place] |= {'retry_removed': GAUSS[:1] + X, 'pending': GAUSS[:1] + X}
    assert names() == ['reintroduction', 'plateau', 'reintroduction']
    planned, optional = matrix.pending_reintroduction(report['stages'])
    assert (planned, optional) == (set(GAUSS[:1]), X)


def test_each_listed_fit_has_its_stage_kind_and_dataset(matrix):
    report = _report(matrix, [GAUSS])
    report['fits'][0]['kind'] = 'cell'
    assert (
        matrix.fits_problem(report) == 'a listed fit has the wrong kind or dataset for its stage'
    )
    report = _report(matrix, [GAUSS])
    report['fits'][0]['scope'] = 'bank2'
    assert (
        matrix.fits_problem(report) == 'a listed fit has the wrong kind or dataset for its stage'
    )
    # A current report names every fit's stage; an archived one names none.
    report = _report(matrix, [GAUSS])
    del report['fits'][0]['stage_index']
    assert matrix.fits_problem(report) == 'a listed fit does not name its stage'
    report = _report(matrix, [GAUSS])
    del report['fits_indexed']
    assert (
        matrix.fits_problem(report)
        == 'the listed fits name their stages in a report that does not say so'
    )
