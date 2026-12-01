"""Compare the normalized offline provider captures in canonical units."""

import json
import math

import pytest

from tests.fixtures.assistant_sequence.oracles import FAMILIES, ROOT

CAPTURES = ROOT / 'tests/fixtures/assistant_sequence'
PROVIDERS = ('chatgpt', 'claude', 'copilot')
INPUT_FIELDS = {'case', 'fixture_digest', 'scope', 'givens', 'anchors', 'sequence_version'}


def compare(expected, received):
    if isinstance(expected, dict):
        assert isinstance(received, dict) and expected.keys() == received.keys(), (
            'Each provider must return the same complete structured report'
        )
        for field in expected:
            compare(expected[field], received[field])
    elif isinstance(expected, list):
        assert isinstance(received, list) and len(expected) == len(received), (
            'A provider must preserve the order and number of report rows'
        )
        for left, right in zip(expected, received, strict=True):
            compare(left, right)
    elif type(expected) in {float, int}:
        assert (
            type(received) in {float, int}
            and math.isfinite(expected)
            and math.isfinite(received)
            and abs(expected - received) <= 1e-10 + 1e-8 * max(abs(expected), abs(received))
        ), 'Provider results must agree within the parity bound in canonical units'
    else:
        assert type(expected) is type(received) and expected == received, (
            'Provider results must preserve each unit, status, reason and identity'
        )


@pytest.mark.parametrize('case', tuple(FAMILIES))
def test_recorded_providers_agree_on_inputs_and_engine_report(case):
    captures = {}
    for provider in PROVIDERS:
        path = CAPTURES / case / f'{provider}.json'
        assert path.is_file(), 'Every provider and case requires an owner-recorded offline capture'
        record = json.loads(path.read_text(encoding='utf-8'))
        assert record['provider'] == provider and record['case'] == case, (
            'Each capture must name the provider and project that produced it'
        )
        assert all(record[name] for name in ('model', 'runtime_pin', 'instruction_digest')), (
            'Each provider capture must carry its model, runtime and instruction provenance'
        )
        calls = [
            call
            for call in record['tool_calls']
            if call['name'] in {'run_fit_sequence', 'run_fit'}
        ]
        assert [call['name'] for call in calls] == ['run_fit_sequence'], (
            'Each conversation must run one standard sequence without separate per-stage fits'
        )
        (call,) = calls
        assert set(call['inputs']) == INPUT_FIELDS and call['inputs']['case'] == case, (
            'The capture must retain all canonical inputs for the recorded project'
        )
        compare(call['result'], record['final_report'])
        assert call['result']['stages'] and call['result']['parameters'], (
            'Each capture must include actual stages and fitted parameters'
        )
        captures[provider] = call
    baseline = captures['chatgpt']
    for provider in ('claude', 'copilot'):
        assert baseline['inputs'] == captures[provider]['inputs'], (
            'All providers must call the engine with identical canonical inputs'
        )
        compare(baseline['result'], captures[provider]['result'])


@pytest.mark.parametrize('wrong', [2.4, '2.0', float('nan')], ids=['value', 'unit-type', 'nan'])
def test_report_comparison_refuses_a_bad_numeric_result(wrong):
    with pytest.raises(AssertionError, match='parity bound'):
        compare(
            {'parameter': {'value': 2.0, 'unit': 'angstrom'}},
            {'parameter': {'value': wrong, 'unit': 'angstrom'}},
        )
