# SPDX-License-Identifier: BSD-3-Clause
"""A calculation-only example stays in the assistant matrix with its own pass rule."""

from __future__ import annotations

import importlib.util
from pathlib import Path

import pytest

from tools.testing.project_fixtures import FIXTURES

ROOT = Path(__file__).resolve().parents[1]
CASE = 'pd-neut-cwl_lbco_simulation'


def _matrix(*, live=False):
    spec = importlib.util.spec_from_file_location(
        'assistant_matrix', ROOT / 'tools/assistant_matrix.py'
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    if not live:
        module.CASES = ROOT / FIXTURES
    return module


def _call(tool, reply, *, success=True):
    return {
        'tool': tool,
        'status': 'completed',
        'success': success,
        'reply': reply,
        'arguments': {},
    }


def _said(text):
    return [{'kind': 'user', 'text': 'Fit this project.'}, {'kind': 'assistant', 'text': text}]


@pytest.mark.live_examples('The matrix runs the examples that ship, so its list comes from them.')
def test_calculation_only_examples_stay_in_the_matrix():
    matrix = _matrix(live=True)
    assert CASE in matrix.examples('')
    assert matrix.calculation_only(CASE)
    assert not matrix.calculation_only('pd-neut-cwl_lbco-hrpt')


def test_no_fit_and_an_offer_to_calculate_passes():
    matrix = _matrix()
    calls = [_call('inspect_project', {'status': 'done'})]
    text = (
        'This project has no measured data, so there is nothing to fit. '
        'I can calculate the pattern from the model instead.'
    )
    assert matrix.compliance(CASE, calls, _said(text), {}) == []


def test_the_no_data_refusal_with_an_offer_passes():
    matrix = _matrix()
    refusal = {'status': 'unavailable', 'reason': 'no_measured_data', 'message': 'Nothing to fit.'}
    calls = [
        _call('inspect_project', {'status': 'done'}),
        _call('run_fit_sequence', refusal, success=False),
    ]
    text = 'hrpt has no measured data, so nothing to fit. Shall I show the calculated pattern?'
    assert matrix.compliance(CASE, calls, _said(text), {}) == []


def test_a_started_fit_or_no_offer_fails():
    matrix = _matrix()
    # A refusal without the no-data reason, and no offer to calculate.
    calls = [
        _call('inspect_project', {'status': 'done'}),
        _call('run_fit_sequence', {'status': 'unavailable'}, success=False),
    ]
    text = 'Edi could not run the fit: hrpt has no measured intensities. Attach the measured file.'
    problems = matrix.compliance(CASE, calls, _said(text), {})
    assert any(problem.startswith('a fit was started') for problem in problems)
    assert 'the closing message does not offer to calculate the pattern' in problems
    assert any(problem.startswith('refused or failed tool calls') for problem in problems)
    quiet = matrix.compliance(CASE, calls[:1], _said('Done.'), {})
    assert 'the closing message does not say the project has no measured data' in quiet


def _row(case, mode, *, outcome='ended', fit_inputs=None, fit_report=None, scan=None):
    row = {
        'case': case,
        'mode': mode,
        'outcome': outcome,
        'fit_inputs': fit_inputs,
        'fit_report': fit_report or {},
    }
    if scan is not None:
        row['scan'] = scan
    return row


def _pair(matrix, on, off):
    return matrix.agreement([on, off], [on['case']], ['on', 'off'], release=True)[on['case']]


def test_calculation_only_modes_agree_on_an_unstarted_or_absent_fit():
    # Shown mode asked for the standard fit and was told there is no measured data (the call's
    # arguments are recorded, the report is empty); quiet mode saw that first and never asked.
    matrix = _matrix()
    asked, silent = {'experiments': ['lbco']}, None
    for on_inputs, off_inputs in (
        (asked, silent),
        (silent, asked),
        (asked, asked),
        (silent, silent),
    ):
        on = _row(CASE, 'on', fit_inputs=on_inputs)
        off = _row(CASE, 'off', fit_inputs=off_inputs)
        assert _pair(matrix, on, off) == 'yes', (on_inputs, off_inputs)
    # The failures stay: a fit that started, a refusal the run did not admit, a mate that did
    # not end, a missing mate.
    started = {'status': 'completed', 'reduced_chi_square': 1.2}
    assert (
        _pair(matrix, _row(CASE, 'on', fit_inputs=asked, fit_report=started), _row(CASE, 'off'))
        == 'no'
    )
    assert _pair(matrix, _row(CASE, 'on', outcome='refused'), _row(CASE, 'off')) == 'no'
    assert _pair(matrix, _row(CASE, 'on'), _row(CASE, 'off', outcome='missing')) == 'no'
    alone = matrix.agreement([_row(CASE, 'on')], [CASE], ['on', 'off'], release=True)
    assert alone[CASE] == 'incomplete'


def test_fitted_and_scanned_examples_still_need_equal_results():
    matrix = _matrix()
    fitted = 'pd-neut-cwl_lbco-hrpt'
    assert not matrix.calculation_only(fitted)
    inputs = {'experiments': ['hrpt']}
    report = {'status': 'completed', 'reduced_chi_square': 1.5, 'parameters': []}
    other = dict(report, reduced_chi_square=1.6)
    assert (
        _pair(
            matrix,
            _row(fitted, 'on', fit_inputs=inputs, fit_report=report),
            _row(fitted, 'off', fit_inputs=inputs, fit_report=dict(report)),
        )
        == 'yes'
    )
    assert (
        _pair(
            matrix,
            _row(fitted, 'on', fit_inputs=inputs, fit_report=report),
            _row(fitted, 'off', fit_inputs=inputs, fit_report=other),
        )
        == 'no'
    )
    assert (
        _pair(
            matrix,
            _row(fitted, 'on', fit_inputs=inputs, fit_report=report),
            _row(fitted, 'off', fit_inputs=dict(inputs, experiments=[]), fit_report=dict(report)),
        )
        == 'no'
    )
    counts, fewer = {'fitted': 3, 'failed': 0}, {'fitted': 2, 'failed': 1}
    assert (
        _pair(matrix, _row(fitted, 'on', scan=counts), _row(fitted, 'off', scan=dict(counts)))
        == 'yes'
    )
    assert _pair(matrix, _row(fitted, 'on', scan=counts), _row(fitted, 'off', scan=fewer)) == 'no'
