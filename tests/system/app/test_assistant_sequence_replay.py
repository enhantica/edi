"""Replay captured sequence calls through the app and check the native report card."""

import json
import os
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import CASES, FAMILIES
from tests.integration.app.assistant_sequence_replay import replay_turn
from tests.system.py.test_assistant_sequence_recordings import (
    CAPTURES,
    PROVIDERS,
    assert_canonical_call,
    compare,
    fixture_digest,
)

pytestmark = pytest.mark.skipif(
    os.name == 'nt', reason='The external offline peers use shell launchers'
)


def assert_displayed(table, rendered):
    expected = ' '.join(table.split())
    actual = ' '.join(' '.join(rendered).split())
    assert expected and expected in actual, (
        'The visible native fit card must show the engine report table verbatim'
    )


@pytest.mark.parametrize('provider', PROVIDERS)
def test_offline_fit_turn_reaches_each_real_adapter(tmp_path, monkeypatch, provider):
    # Protocol control for the adapter before owner captures are available.
    # The peer only supplies a tool request and emits no fit numbers.
    source = CASES / 'pd-neut-cwl_lbco-hrpt/project'
    witness = tmp_path / 'engine'
    shutil.copytree(source, witness)
    scope = {'experiments': ['hrpt']}
    givens = {'subset': ['experiment.peak.broad_lorentz_x']}
    expected = edi.Project.load(witness).fit_sequence(scope=scope, givens=givens)
    assert expected['status'] == 'completed' and expected['parameters'], (
        'The controlled turn must correspond to an actual completed engine fit'
    )
    report, rendered = replay_turn(
        tmp_path, monkeypatch, provider, source, {'scope': scope, 'givens': givens}
    )
    table = expected.pop('table')
    compare(expected, report)
    assert_displayed(table, rendered)


@pytest.mark.parametrize('case', tuple(FAMILIES))
@pytest.mark.parametrize('provider', PROVIDERS)
def test_owner_capture_reaches_the_real_adapter_and_panel(tmp_path, monkeypatch, case, provider):
    source = CASES / case / 'project'
    path = CAPTURES / case / f'{provider}.json'
    assert path.is_file(), 'This provider and case require their owner capture before replay'
    record = json.loads(path.read_text(encoding='utf-8'))
    assert (record['provider'], record['case']) == (provider, case), (
        'The runtime and staged project must match the capture identity'
    )
    dispatches = [
        tool for tool in record['tool_calls'] if tool['name'] in {'run_fit_sequence', 'run_fit'}
    ]
    assert [tool['name'] for tool in dispatches] == ['run_fit_sequence'], (
        'The recorded turn must contain one standard fit without extra fit dispatches'
    )
    (call,) = dispatches
    inputs = call['inputs']
    assert_canonical_call(inputs, case, fixture_digest(source))
    expected = dict(record['final_report'])
    compare(call['result'], expected)
    arguments = {key: inputs[key] for key in ('scope', 'givens') if inputs[key] is not None}
    report, rendered = replay_turn(tmp_path, monkeypatch, provider, source, arguments)
    table = expected.pop('table')
    compare(expected, report)
    assert_displayed(table, rendered)
