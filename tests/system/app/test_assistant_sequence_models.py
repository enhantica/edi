"""Verify model choices across a real offline provider handoff and catalogue update."""

import json
import os
from pathlib import Path

import pytest

from tests.integration.app.assistant_sequence_replay import (
    FINAL,
    PROMPT,
    connect_external,
    rows,
    start_actor,
)
from tests.system.py import test_e11_t5_dev_native_integration as native

pytestmark = pytest.mark.skipif(
    os.name == 'nt', reason='The external offline peer uses a shell launcher'
)


def offered(actor, model):
    return native.qml(
        actor,
        '(function(){const m=Session.assistant.models;'
        'for(let index=0;index<m.count;index++)'
        f'if(m.text(index,"id")==={json.dumps(model)})return true;'
        'return false;})()',
    )


@pytest.fixture(scope='module')
def transitioned_choices(tmp_path_factory):
    with pytest.MonkeyPatch.context() as environment:
        actor, wire = start_actor(
            tmp_path_factory.mktemp('model-transition') / 'actor',
            'copilot',
            environment,
            calls=(),
            scenario='copilot-model-refresh',
        )
    try:
        connect_external(actor, 'chatgpt')
        native.qml(actor, 'Session.assistant.selectedModel = "gpt-6.1-sol"')
        assert native.qml(actor, 'Session.assistant.selectedModel') == 'gpt-6.1-sol', (
            'The first provider must have a selected model absent from Copilot'
        )
        settings = Path(actor.last['test_settings']['path']).read_text(encoding='utf-8')
        assert 'gpt-6.1-sol' in settings, (
            'The first provider model must be saved before switching accounts'
        )
        native.qml(actor, 'Session.assistant.disconnectAccount()')
        actor.until(lambda row: not row['ui']['connected'])
        connect_external(actor, 'copilot')
        actor.until(lambda _row: offered(actor, 'gpt-6.2-sol'))
        fresh = (
            native.qml(actor, 'Session.assistant.selectedModel'),
            native.qml(actor, 'Session.assistant.selectedEffort'),
            actor.last['ui']['last_error'],
        )
        native.qml(actor, 'Session.assistant.selectedModel = "gpt-4.1"')
        refreshed = None
        for count in (1, 2):
            actor.until(lambda _row: native.qml(actor, 'Session.assistant.draftAdmissionReady'))
            assert native.qml(actor, f'Session.assistant.submitDraft({json.dumps(PROMPT)})'), (
                'Both Copilot turns must be admitted by the actual composer'
            )
            actor.until(
                lambda row, count=count: (
                    row['ui']['state'] == 'idle'
                    and sum(FINAL in message['text'] for message in row['ui']['messages']) == count
                )
            )
            if count == 1:
                refreshed = (
                    offered(actor, 'fixture-added-model'),
                    native.qml(actor, 'Session.assistant.selectedModel'),
                )
        return fresh, refreshed, rows(wire)
    finally:
        actor.close()


def test_fresh_copilot_ignores_the_previous_providers_saved_model(transitioned_choices):
    fresh, _, _ = transitioned_choices
    assert fresh == ('gpt-6.2-sol', 'medium', ''), (
        'Fresh Copilot sign-in must use its default without a notice from the saved ChatGPT choice'
    )


def test_explicit_copilot_model_survives_catalogue_refresh(transitioned_choices):
    _, refreshed, events = transitioned_choices
    assert refreshed == (True, 'gpt-4.1'), (
        'The composer must show the newly offered model and retain the explicit selection'
    )
    prompts = [
        (index, item['model'])
        for index, item in enumerate(events)
        if item['event'] == 'copilot-prompt-settings'
    ]
    assert [model for _, model in prompts] == ['gpt-4.1', 'gpt-4.1'], (
        'The runtime must actually receive both turns under the explicit choice'
    )
    scans = [
        index for index, item in enumerate(events) if item['event'] == 'copilot-catalogue-refresh'
    ]
    assert len(scans) == 1 and prompts[0][0] < scans[0] < prompts[1][0], (
        'The genuine catalogue refresh must occur between two measured provider turns'
    )


def test_default_copilot_uses_acp_while_the_headless_trial_is_pending(transitioned_choices):
    _, _, events = transitioned_choices
    assert any(event['event'] == 'launch' and '--acp' in event['argv'] for event in events), (
        'The default Copilot conversation must launch in ACP mode'
    )
    sessions = {event['session'] for event in events if event['event'] == 'copilot-session-open'}
    assert sessions, 'Default Copilot must open an ACP session while the headless trial is pending'
    prompts = [event for event in events if event['event'] == 'prompt']
    assert prompts and all(event['session'] in sessions for event in prompts), (
        'Default Copilot must send its actual prompts through opened ACP sessions'
    )
    # Account and catalogue queries may use the headless RPC process.
    assert not any(event['event'] == 'copilot-headless-session-create' for event in events), (
        'Opening and using the default route must not create a headless conversation'
    )
