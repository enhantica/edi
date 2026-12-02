# SPDX-License-Identifier: BSD-3-Clause
"""Offline tests for the assistant matrix runner."""

import argparse
import json
import subprocess
import sys

import pytest

from tools import assistant_matrix as matrix

CASE = 'pd-xray-cwl_pbso4-lab'
SCHEDULE = [
    'scale',
    'background',
    'profile',
    'asymmetry',
    'wavelength_ratio',
    'absorption',
    'adp',
    'coordinates',
]


@pytest.fixture
def fit():
    return {
        'family': 'powder_cw',
        'status': 'completed',
        'reason': 'plateau',
        'project_restored': False,
        'reduced_chi_square': 2.97257,
        'stages': [
            {
                'name': 'scale',
                'scope': '',
                'status': 'accepted',
                'tried': ['a', 'c'],
                'accepted': ['a', 'c'],
                'pair': {'first': 'a', 'second': 'c', 'r': -0.98},
                'stopping_rule': 'chi_square_change',
                'chi_square_after': 3.2,
            },
            *[{'name': name, 'scope': '', 'status': 'skipped'} for name in SCHEDULE[1:]],
        ],
        'terminal_trials': [
            {
                'name': 'plateau',
                'scope': '',
                'status': 'accepted',
                'stopping_rule': 'chi_square_change',
                'chi_square_after': 2.97257,
            },
        ],
    }


def test_standard_fit_requires_order_and_a_real_correlation_retry(fit):
    assert matrix.sequence_problems(CASE, fit) == []
    stage = fit['stages'][0]
    stage['pair']['r'] = -0.997
    stage['undone'] = True
    assert any('pair above' in p for p in matrix.sequence_problems(CASE, fit))
    stage['status'] = 'reduced'
    assert any('pair above' in p for p in matrix.sequence_problems(CASE, fit))
    stage.update(
        accepted=['a'],
        retry_removed=['c'],
        first_stopping_rule='chi_square_change',
        chi_square_trial=3.1,
    )
    fit['terminal_trials'].insert(
        0, {'name': 'reintroduction', 'scope': '', 'status': 'rejected', 'tried': ['c']}
    )
    assert any('retry population' in p for p in matrix.sequence_problems(CASE, fit))
    stage.update(retry_n_free=2, retry_max_abs_correlation=0.991)
    assert any('retry correlation' in p for p in matrix.sequence_problems(CASE, fit))
    stage['retry_max_abs_correlation'] = 0.99
    assert matrix.sequence_problems(CASE, fit) == []
    stage.update(retry_n_free=1, retry_max_abs_correlation=None)
    assert matrix.sequence_problems(CASE, fit) == []
    fit['stages'][1:3] = fit['stages'][1:3][::-1]
    assert any('stage plan' in p for p in matrix.sequence_problems(CASE, fit))


def test_joint_opening_requires_each_released_cell_to_have_one_seed_bank():
    paths = ['structure.pbso4.cell.length_a', 'structure.pbso4.cell.length_b']
    stage = {'name': 'scale', 'tried': paths, 'cell_anchors': [{'bank': 'd1a', 'paths': paths}]}
    bank_names = {'d1a', 'lab'}
    assert matrix.stage_cell_seeds_match(stage, 'powder_joint', bank_names)
    stage['cell_anchors'].append({'bank': 'lab', 'paths': paths[:1]})
    assert not matrix.stage_cell_seeds_match(stage, 'powder_joint', bank_names)
    stage['cell_anchors'] = [{'bank': 'unknown', 'paths': paths}]
    assert not matrix.stage_cell_seeds_match(stage, 'powder_joint', bank_names)
    stage['cell_anchors'] = [{'bank': 'd1a', 'paths': paths[:1]}]
    assert not matrix.stage_cell_seeds_match(stage, 'powder_joint', bank_names)


def test_hand_back_requires_a_matching_terminal_reason(fit):
    fit.update(status='handed_back', reason='missing_covariance')
    fit['stages'] = fit['stages'][:2]
    fit['terminal_trials'] = []
    fit['stages'][-1].update(status='handed_back', reason='missing_covariance')
    assert matrix.sequence_problems(CASE, fit) == []
    fit['stages'][-1]['reason'] = 'different_reason'
    assert any('validated hand-back' in p for p in matrix.sequence_problems(CASE, fit))


def test_closing_message_must_give_the_result_and_tools_must_complete(fit):
    call = {
        'tool': 'run_fit_sequence',
        'status': 'completed',
        'success': True,
        'arguments': {},
        'reply': {'status': 'done', 'adopted': True},
    }
    transcript = [{'kind': 'assistant', 'text': 'Reduced chi-square was **2.973**.'}]
    assert matrix.compliance(CASE, [call], transcript, fit) == []
    assert matrix.compliance(CASE, [call, call], transcript, fit)
    transcript[-1]['text'] = 'Reduced chi-square was 1.16.'
    assert matrix.compliance(CASE, [call], transcript, fit)
    transcript[-1]['text'] = 'Reduced chi-square was 2.973.'
    failed_call = {**call, 'tool': 'inspect_data', 'reply': {'status': 'unavailable'}}
    assert matrix.compliance(CASE, [call, failed_call], transcript, fit)
    assert matrix.compliance(
        CASE, [call, {**failed_call, 'reply': {}, 'success': False}], transcript, fit
    )
    for tool in ('set_parameters', 'edit_relation', 'estimate_background'):
        assert any(
            tool in problem
            for problem in matrix.compliance(CASE, [{**call, 'tool': tool}, call], transcript, fit)
        )
    save = {**call, 'tool': 'save_project'}
    assert matrix.compliance(CASE, [call, save], transcript, fit) == []
    assert matrix.compliance(CASE, [save, call], transcript, fit)
    assert matrix.compliance(CASE, [call, save, save], transcript, fit)


def test_beer_requires_the_weighted_fullprof_objective():
    # FullProf's two profiles and edi's observation masks, pooled with the written 0.5 weights.
    report = {'n_points': 5641, 'n_free': 75, 'reduced_chi_square': 7.15}
    failed = []
    assert matrix.lower_objective_limit(matrix.BEER_CASE, report, 75, failed) is not None, (
        'The matched FullProf BEER objective must pass'
    )
    assert not failed, 'A comparable BEER objective inside the interval must leave no failure'
    pin = matrix.load(matrix.CASES / matrix.BEER_CASE / 'expected.json', {})['quantities'][
        'reduced_chi_square'
    ]['value']
    lower = {**report, 'reduced_chi_square': pin}
    assert not matrix.compare(matrix.BEER_CASE, lower)['failed'], (
        'A lower positive BEER objective must pass on the matched population'
    )
    for changed in (
        {'n_points': report['n_points'] + 1},
        {'n_free': report['n_free'] - 1},
        {'reduced_chi_square': 0},
        {'reduced_chi_square': float('nan')},
        {'reduced_chi_square': 2 * report['reduced_chi_square']},
    ):
        numbers = matrix.compare(matrix.BEER_CASE, {**lower, **changed})
        assert any('independent reduced chi-square' in problem for problem in numbers['failed']), (
            'BEER must reject an unmatched population or invalid or higher objective'
        )


def test_lower_comparable_objective_waives_only_present_fitted_values(monkeypatch, tmp_path):
    monkeypatch.setattr(matrix, 'CASES', tmp_path)
    example = tmp_path / CASE
    example.mkdir()

    def spec(value, tolerance):
        return {'kind': 'reference', 'value': value, 'tol_abs': tolerance}

    expected = {
        'schema': 1,
        'quantities': {
            'n_free': spec(33, 0),
            'rwp': spec(0.084, 0.001),
            'param.cell_length_c.value': spec(6.96026, 0.00015),
        },
    }
    (example / 'expected.json').write_text(json.dumps(expected), encoding='utf-8')
    report = {
        'n_free': 33,
        'n_points': 5799,
        'rwp': 0.084,
        'reduced_chi_square': 2.97257,
        'parameters': [{'name': 'pbso4.cell.length_c', 'value': 6.96050}],
    }
    numbers = matrix.compare(CASE, report)
    assert not numbers['failed']
    (question,) = numbers['reference_questions']
    assert all(
        field in question for field in (CASE, 'param.cell_length_c.value', '6.9605', '6.96026')
    ), 'An out-of-limit fitted value must identify its case, parameter and both values'
    reference = matrix.lower_objective_limit(CASE, report, 33, [])
    assert reference is not None, 'The PbSO4 run must have a comparable FullProf objective'
    assert f'reduced chi-square edi 2.97257, FullProf {reference:.6g}' in question, (
        'The reference question must include both objectives'
    )
    higher = matrix.compare(CASE, {**report, 'reduced_chi_square': reference + 0.0001})
    assert higher['failed'] == ['param.cell_length_c.value 6.9605 vs 6.96026'], (
        'An out-of-limit parameter must fail at a higher objective within the interval'
    )
    assert matrix.compare(CASE, {**report, 'parameters': []})['failed'] == [
        'param.cell_length_c.value: missing reference quantity',
    ]
    for changed in ({'n_free': 32}, {'n_points': 5800}, {'reduced_chi_square': 2.5}, {'rwp': 0.1}):
        assert matrix.compare(CASE, {**report, **changed})['failed']


def row(case, mode, verdict='pass'):
    return {
        'case': case,
        'mode': mode,
        'green': True,
        'outcome': 'ended',
        'sequence': 'completed',
        'reduced_chi_square': 1.5,
        'fit_inputs': {},
        'fit_report': {'reduced_chi_square': 1.5},
        'numbers': {'failed': []},
        'compliance': [],
        'judge': {'verdict': verdict},
        'seconds': 1,
    }


def test_pair_requires_both_modes_and_canonical_parity():
    on, off = row(CASE, 'on'), row(CASE, 'off')
    off['fit_report']['values'] = {'path': 1e-9}
    on['fit_report']['values'] = {'path': 1.05e-9}
    assert matrix.agreement([on, off], [CASE], ['on', 'off'], release=True) == {CASE: 'yes'}
    off['fit_report']['values'] = {'path': 2e-9}
    assert matrix.agreement([on, off], [CASE], ['on', 'off'], release=True) == {CASE: 'no'}
    assert matrix.agreement([on], [CASE], ['on'], release=True) == {CASE: 'incomplete'}


@pytest.mark.parametrize(
    ('extra', 'judge_verdict', 'disagree', 'exit_code'),
    [
        ([], 'pass', False, 0),
        ([], 'not run', False, 1),
        ([], 'pass', True, 1),
        (['--examples', CASE], 'not run', False, 0),
    ],
)
def test_main_enforces_release_pair_and_judge(
    monkeypatch, tmp_path, extra, judge_verdict, disagree, exit_code
):
    app = tmp_path / 'app'
    app.touch()
    monkeypatch.setattr(
        sys, 'argv', ['matrix', '--approve', '--app', str(app), '--output', str(tmp_path), *extra]
    )
    monkeypatch.setattr(matrix, 'examples', lambda chosen: [CASE] if chosen else [CASE, 'other'])
    monkeypatch.setattr(matrix, 'require_current_app', lambda _app: None)
    monkeypatch.setattr(matrix, 'run_app', lambda *_args, **_kwargs: 0)

    def checked(case, _out, _code, args, *, show):
        assert args.judge == (not extra)
        result = row(case, 'on' if show else 'off', judge_verdict)
        if disagree and show:
            result['fit_report']['reduced_chi_square'] = 1.6
        return result

    monkeypatch.setattr(matrix, 'check_run', checked)
    assert matrix.main() == exit_code


def test_stale_app_is_refused_before_capture(monkeypatch, tmp_path):
    monkeypatch.setattr(matrix, 'edi_revision', lambda: 'a' * 40)
    monkeypatch.setattr(
        subprocess,
        'run',
        lambda *_args, **_kwargs: subprocess.CompletedProcess(
            'app', 0, stdout='b' * 40 + '\n', stderr=''
        ),
    )
    with pytest.raises(SystemExit, match='does not match this checkout'):
        matrix.require_current_app(tmp_path / 'app')


def test_release_cannot_request_only_one_mode(monkeypatch, tmp_path, capsys):
    app = tmp_path / 'app'
    app.touch()
    monkeypatch.setattr(
        sys,
        'argv',
        ['matrix', '--approve', '--app', str(app), '--output', str(tmp_path), '--modes', 'off'],
    )
    with pytest.raises(SystemExit) as stopped:
        matrix.matrix_options()
    assert stopped.value.code == 2
    assert 'requires both Show actions modes' in capsys.readouterr().err


def test_recordings_require_the_approved_model(monkeypatch, tmp_path, capsys):
    app = tmp_path / 'app'
    app.touch()
    monkeypatch.setattr(
        sys,
        'argv',
        [
            'matrix',
            '--approve',
            '--capture',
            '--app',
            str(app),
            '--output',
            str(tmp_path),
            '--model',
            'gpt-6-luna',
        ],
    )
    with pytest.raises(SystemExit) as stopped:
        matrix.matrix_options()
    assert stopped.value.code == 2
    assert 'recordings require GPT-6.2 Sol at medium effort' in capsys.readouterr().err


@pytest.mark.parametrize(
    ('returncode', 'reply', 'verdict'),
    [
        (0, '{"pass": true}', 'pass'),
        (0, '{"pass": false}', 'fail'),
        (0, '{"pass": "false"}', 'unavailable'),
        (1, '{"pass": true}', 'unavailable'),
    ],
)
def test_judge_requires_a_successful_process_and_boolean(monkeypatch, returncode, reply, verdict):
    monkeypatch.setattr(matrix, 'codex_executable', lambda: 'codex')
    monkeypatch.setattr(
        subprocess,
        'run',
        lambda *_args, **_kwargs: subprocess.CompletedProcess(
            'codex',
            returncode,
            stdout=reply,
            stderr='',
        ),
    )
    args = argparse.Namespace(model='gpt-6.2-sol', judge_effort='high')
    assert matrix.judge([], CASE, '', args)['verdict'] == verdict


def test_process_exit_is_part_of_each_row_verdict(monkeypatch, tmp_path):
    monkeypatch.setattr(
        matrix,
        'load',
        lambda path, fallback: {'outcome': 'ended'} if path.name == 'record.json' else fallback,
    )
    monkeypatch.setattr(matrix, 'compliance', lambda *_args: [])
    monkeypatch.setattr(matrix, 'provenance_problems', lambda *_args: [])
    monkeypatch.setattr(matrix, 'recording', lambda *_args, **_kwargs: {})
    report = {
        'status': 'completed',
        'reduced_chi_square': 1.5,
        'parameters': [],
    }
    native_call = {
        'tool': 'run_fit_sequence',
        'arguments': {},
        'reply': {'report': report},
    }
    monkeypatch.setattr(matrix, 'tool_calls', lambda _data: [native_call])
    monkeypatch.setattr(matrix, 'compare', lambda *_args: {'failed': []})
    args = argparse.Namespace(judge=False)
    assert matrix.check_run(CASE, tmp_path, 0, args, show=True)['green']
    assert not matrix.check_run(CASE, tmp_path, 124, args, show=True)['green']


def test_capture_rejects_runtime_or_model_drift(monkeypatch):
    revision = 'a' * 40
    monkeypatch.setattr(matrix, 'edi_revision', lambda: revision)
    monkeypatch.setattr(matrix, 'runtime_pin', lambda: 'codex 0.172.0')
    record = {
        'edi_revision': revision,
        'model': 'gpt-6.2-sol',
        'effort': 'medium',
        'submitted_prompt': 'Fit this project.',
    }
    data = (matrix.ROOT / 'data/assistant/instructions.md').read_bytes()
    exchange = {
        'build': revision,
        'instructions_sha256': matrix.hashlib.sha256(
            data.replace(b'{{build_commit}}', revision.encode())
        ).hexdigest(),
        'runtime': {'version': 'codex-app-server 0.172.0', 'sha256': 'b' * 64},
        'model': record['model'],
        'effort': record['effort'],
        'submitted_prompt': record['submitted_prompt'],
        'assistant_terminal': {
            'status': 'completed',
            'native_settlement': 'settled',
            'message_status': 'completed',
            'text': 'The fit completed.',
        },
    }
    assert matrix.provenance_problems(record, exchange) == []
    exchange['model'] = 'default-model'
    exchange['runtime']['version'] = 'codex-cli 0.1.0'
    assert len(matrix.provenance_problems(record, exchange)) == 2


def test_objective_change_uses_the_reported_destination():
    message = 'The reduced χ² fell from **241.50 to 1.958**.'
    assert matrix.reports_objective(message, 1.9578)
    assert not matrix.reports_objective(message, 241.50)


def test_capture_checks_native_completion_of_the_current_projected_row():
    visible = {
        'id': 'message',
        'kind': 'assistant',
        'status': 'in_progress',
        'text': 'Fit finished.',
    }
    native = {**visible, 'status': 'completed'}
    work = {
        'scope_coverage': {
            'turns': [
                {
                    'attempt_id': 'current',
                    'terminal': {'state': 'observed', 'value': 'completed'},
                    'native_settlement': 'settled',
                }
            ]
        },
        'history_evidence': [
            {
                'row_id': 'message',
                'attempt_id': {'state': 'observed', 'value': 'current'},
                'row': native,
            }
        ],
    }
    assert (
        matrix.capture_exchange({}, work, [visible])['assistant_terminal']['message_status']
        == 'completed'
    )
    native['text'] = 'Different text.'
    assert (
        matrix.capture_exchange({}, work, [visible])['assistant_terminal']['message_status']
        == 'in_progress'
    )
    native['text'] = visible['text']
    work['history_evidence'][0]['attempt_id']['value'] = 'previous'
    assert (
        matrix.capture_exchange({}, work, [visible])['assistant_terminal']['message_status']
        == 'in_progress'
    )
