"""Verify model choices across a real offline provider handoff and catalogue update."""

import json
import os
from pathlib import Path

import pytest

from tests.fixtures.assistant_sequence.instructions import check_canonical_text
from tests.integration.app.assistant_sequence_replay import (
    FINAL,
    PROMPT,
    connect_external,
    rows,
    start_actor,
)
from tests.integration.app.test_provider_runtime import ROOT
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


def test_headless_copilot_conversation_delivers_replacement_text_and_closed_tools(
    tmp_path, monkeypatch
):
    actor, wire = start_actor(
        tmp_path / 'headless', 'copilot', monkeypatch, calls=(), scenario='copilot-headless-trial'
    )
    try:
        connect_external(actor, 'copilot')
        actor.until(lambda _row: native.qml(actor, 'Session.assistant.draftAdmissionReady'))
        assert native.qml(actor, f'Session.assistant.submitDraft({json.dumps(PROMPT)})'), (
            'The selected trial route must admit a real app turn'
        )
        actor.until(
            lambda row: (
                any(item['event'] == 'copilot-headless-session-create' for item in rows(wire))
                or any(FINAL in message['text'] for message in row['ui']['messages'])
            )
        )
        events = rows(wire)
        creates = [item for item in events if item['event'] == 'copilot-headless-session-create']
        assert len(creates) == 1, (
            'The requested P1 route must reach a headless conversation create on the wire'
        )
        assert not any(item['event'] == 'copilot-session-open' for item in events), (
            'The headless trial must own its conversation without opening an ACP session'
        )
        prompt = creates[0]['params']['systemMessage']
        assert prompt['mode'] == 'replace', 'Headless Copilot must replace its system instructions'
        source = (ROOT / 'data/assistant/instructions.md').read_text(encoding='utf-8')
        check_canonical_text(source, prompt['content'])
        (argv,) = [
            item['argv']
            for item in events
            if item['event'] == 'launch'
            and '--headless' in item['argv']
            and '--available-tools' in item['argv']
        ]
        assert not {'--allow-all', '--yolo', '--disable-builtin-mcps'}.intersection(argv), (
            'The headless launch must enforce a closed allowlist while allowing GitHub web search'
        )
        available = set(argv[argv.index('--available-tools') + 1].split(','))
        searches = available & {'web_search', 'github-mcp-server-web_search', 'github-web_search'}
        catalogue = next(item['names'] for item in events if item['event'] == 'mcp-tools')
        assert len(searches) == 1 and available == {
            'skill',
            'web_fetch',
            *searches,
            *(f'edi-{name}' for name in catalogue),
        }, 'The actual headless route must offer only the permitted web, skill and edi tools'
    finally:
        actor.close()
