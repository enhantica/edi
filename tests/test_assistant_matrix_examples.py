# SPDX-License-Identifier: BSD-3-Clause
"""A calculation-only example stays in the assistant matrix with its own pass rule."""

from __future__ import annotations

import importlib.util
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CASE = 'pd-neut-cwl_lbco_simulation'


def _matrix():
    spec = importlib.util.spec_from_file_location(
        'assistant_matrix', ROOT / 'tools/assistant_matrix.py'
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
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


def test_calculation_only_examples_stay_in_the_matrix():
    matrix = _matrix()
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
