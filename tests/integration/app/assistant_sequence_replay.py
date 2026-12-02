"""Replay a finite provider turn with real adapters and an offline runtime peer."""

import json
import os
import shutil
from pathlib import Path

from tests.integration.app.test_assistant_misfit_workflow import replies
from tests.integration.app.test_provider_runtime import ROOT, stage_install
from tests.system.py import test_e11_t5_dev_native_integration as native

ACCOUNT_ID = '74a19d00-ab57-4efb-9ec0-e7e0cf80ca01'
PROMPT = 'Run the recorded standard fit on the current project.'
FINAL = 'The recorded turn has ended.'
REPLAY_TERMINAL_SECONDS = 60
BINARY = ROOT / 'build/app/assistant-ui-probe/assistant_real_owner_probe'


def rows(path):
    return [json.loads(line) for line in path.read_text(encoding='utf-8').splitlines()]


def start_actor(folder, provider, monkeypatch, *, calls=None, scenario='', terminal=None):
    folder.mkdir()
    wire = folder / 'provider.jsonl'
    config = {'turns': [list(calls or ())]}
    if terminal is not None:
        config.update(
            final_text=terminal['text'],
            fixture_provider_terminal={'status': terminal['status'], 'error_presence': 'null'},
        )
    binary = Path(os.environ.get('EDI_ASSISTANT_UI_PROBE', BINARY))
    with monkeypatch.context() as environment:
        if provider != 'chatgpt':
            replay_path = None
            if calls is not None:
                replay_path = folder / 'turn.json'
                replay_path.write_text(
                    json.dumps({
                        'prompt': PROMPT,
                        'final_text': FINAL,
                        'calls': [
                            {'name': call['tool'], 'arguments': call['arguments']}
                            for call in calls
                        ],
                    }),
                    encoding='utf-8',
                )
            binary, _ = stage_install(
                folder, provider, wire, scenario, probe=binary, replay=replay_path
            )
            environment.setenv('EDI_TEST_REPLAY_PROVIDER', provider)
            if scenario == 'copilot-headless-trial':
                environment.setenv('EDI_TEST_COPILOT_HEADLESS_TRIAL', '1')
        actor = native.MainActor(binary, folder, config, False)
    return actor, wire


def connect_external(actor, provider):
    account = (
        native.qml(
            actor,
            'Session.assistant.accounts.find(entry => entry.provider === "chatgpt").id',
        )
        if provider == 'chatgpt'
        else ACCOUNT_ID
    )
    native.qml(
        actor, f'Session.assistant.switchAccount({json.dumps(provider)}, {json.dumps(account)})'
    )
    approval = native.qml(
        actor, 'Session.assistant.acceptConnectionOffer(Session.assistant.contextConsentIdentity)'
    )
    assert approval == 'submitted', 'The selected offline account must own the connection offer'
    actor.until(lambda row: row['ui']['connected'])
    actor.command('accept_context')
    assert not actor.last['ui']['context_consent_required'], (
        'The selected provider must finish the genuine project context admission'
    )


def open_replay_panel(actor):
    if native._unique_input_control(actor.last, 'home.start') is not None:
        actor.command('click', name='home.start')
    if not native._original_toolbar_pane_state(actor)['selected']:
        actor.until(
            lambda row: (
                native._unique_input_control(row, 'assistant.toggle', fully=True) is not None
            )
        )
        actor.command('click', name='assistant.toggle')
    actor.until(lambda _row: native._original_toolbar_pane_state(actor)['opened'])


def assert_captured_turn(actor, project, emitted, capture):
    starts = native._session_wire(actor, 'turn/start')
    assert len(starts) == 1, 'The captured prompt must cross exactly one native turn boundary'
    request = starts[0]['params']
    assert request['input'] and request['input'][0] == {
        'type': 'text',
        'text': capture['submitted_prompt'],
    }, 'The first Codex input must be the captured user prompt verbatim'

    started = [row['params'] for row in emitted if row.get('method') == 'turn/started']
    ended = [row['params'] for row in emitted if row.get('method') == 'turn/completed']
    assert len(started) == len(ended) == 1, (
        'The captured turn must emit exactly one terminal event'
    )
    turn = ended[0]['turn']
    expected = capture['assistant_terminal']
    assert (ended[0]['threadId'], turn['id']) == (request['threadId'], started[0]['turn']['id']), (
        'The terminal event must settle the replayed request'
    )
    assert turn['status'] == expected['status'] and [
        item['text'] for item in turn['items'] if item['type'] == 'agentMessage'
    ] == [expected['text']], 'The replayed terminal event must carry the captured status and text'

    work, _ = native._provider_actual_report(actor, project, status=expected['status'])
    (receipt,) = work['scope_coverage']['turns']
    assert (
        receipt['thread_id']['value'],
        receipt['turn_id']['value'],
        receipt['terminal']['value'],
        receipt['native_settlement'],
    ) == (request['threadId'], turn['id'], expected['status'], expected['native_settlement']), (
        'The native work report must attest settlement of the replayed request'
    )
    messages = [
        (row['kind'], row['status'], row['text'])
        for item in work['history_evidence']
        if item['attempt_id']['value'] == receipt['attempt_id']
        and (row := item['row'])['kind'] in {'user', 'assistant'}
    ]
    assert messages == [
        ('user', 'completed', capture['submitted_prompt']),
        ('assistant', expected['message_status'], expected['text']),
    ], 'The native work report must retain the captured request and closing message'
    assert actor.last['ui']['state'] == 'idle', (
        'The desktop must reach idle on the settled captured turn'
    )


def replay_turn(tmp_path, monkeypatch, provider, source, arguments, *, capture=None):
    call = native.tool_call('run_fit_sequence', 'recorded-fit', **arguments)
    prompt = capture['submitted_prompt'] if capture is not None else PROMPT
    terminal = capture['assistant_terminal'] if capture is not None else None
    actor, wire = start_actor(
        tmp_path / provider, provider, monkeypatch, calls=[call], terminal=terminal
    )
    try:
        project = tmp_path / 'project'
        shutil.copytree(source, project)
        assert actor.command('open', path=str(project))['reply']['opened'], (
            'Replay must load the actual recorded project into the desktop'
        )
        actor.until(lambda row: not row['ui']['project']['calculating'])
        if provider == 'chatgpt':
            actor.connect()
        else:
            connect_external(actor, provider)
            open_replay_panel(actor)
        actor.until(lambda _row: native.qml(actor, 'Session.assistant.draftAdmissionReady'))
        fit_starts = actor.last['ui']['fit_starts']
        assert native.qml(actor, f'Session.assistant.submitDraft({json.dumps(prompt)})'), (
            'The desktop must submit the recorded user turn to the selected adapter'
        )
        if provider == 'chatgpt':
            native._session_completed(actor, 1, seconds=REPLAY_TERMINAL_SECONDS)
            emitted = rows(actor.trace.with_suffix('.sent.jsonl'))
            if capture is not None:
                assert_captured_turn(actor, project, emitted, capture)
            calls = [row['params'] for row in emitted if row.get('method') == 'item/tool/call']
            assert [(item['tool'], item['arguments']) for item in calls] == [
                ('run_fit_sequence', call['arguments'])
            ], 'The Codex conversation must dispatch exactly the recorded tool arguments'
            outcome = replies(actor)['recorded-fit']
            success, result = outcome['success'], outcome['value']
        else:
            actor.until(
                lambda row: (
                    row['ui']['state'] == 'idle'
                    and any(FINAL in message['text'] for message in row['ui']['messages'])
                ),
                seconds=REPLAY_TERMINAL_SECONDS,
            )
            received = rows(wire)
            assert [row['request'] for row in received if row['event'] == 'replay-request'] == [
                {'name': 'run_fit_sequence', 'arguments': call['arguments']}
            ], 'The external provider must send exactly the recorded request to the MCP adapter'
            (outcome,) = [row['result'] for row in received if row['event'] == 'replay-reply']
            success = not outcome.get('isError', False)
            result = json.loads(
                ''.join(item['text'] for item in outcome['content'] if item['type'] == 'text')
            )
        assert actor.command('inspect')['ui']['fit_starts'] == fit_starts + 1, (
            'Exactly one real desktop fit invocation must reach the native worker'
        )
        rendered = native.qml(
            actor,
            """(function () {
                const cards = testAppObjects.snapshot().filter(item =>
                    String(item).includes("AssistantFitReport") && item.visible);
                const text = [];
                const visit = function (item) {
                    if (!item || item.visible === false) return;
                    if (typeof item.text === "string" && item.width > 0 && item.height > 0)
                        text.push(item.text);
                    for (const child of item.children || []) visit(child);
                };
                for (const card of cards) visit(card);
                return text;
            })()""",
        )
        assert success and result.get('report'), (
            'The real adapter must return the structured result from its native fit call'
        )
        return result['report'], rendered
    finally:
        actor.close()
