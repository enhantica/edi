"""Usage and account texts of the built app, against values written for each recorded answer."""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path

import pytest
import test_e11_t5_dev_native_integration as base

ROOT = Path(__file__).resolve().parents[3]
frozen_actor_probe = base.frozen_actor_probe
main_actor = base.main_actor
HERE = Path(__file__).resolve().parent
CASES = json.loads((HERE / 'e11_t5_usage_canonical_cases.json').read_text())


def _sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


PANEL = 'app/qml/Components/AssistantPanel.qml'


def usage_observation_inputs():
    """The built app these checks use."""
    suffix = '.exe' if os.name == 'nt' else ''
    native_probe = ROOT / f'build/app/assistant-ui-probe/assistant_real_owner_probe{suffix}'
    probe = Path(os.environ.get('EDI_ASSISTANT_UI_PROBE') or native_probe).resolve()
    assert probe.is_file(), 'The current usage observation requires the built native Main probe'
    return {'probe': str(probe), 'probe_sha256': _sha(probe)}


def bind_usage_observation(actor, inputs):
    receipt = json.loads((actor.folder / 'selected-probe.json').read_text())
    assert receipt['sha256'] == inputs['probe_sha256'], (
        'The usage witnesses must use the exact native probe selected before startup'
    )


def _retain(actor, name, value):
    # JSON escapes preserve original lone UTF16 units. Encode BEFORE opening/truncating.
    encoded = (json.dumps(value, ensure_ascii=True, indent=2) + '\n').encode('utf-8')
    written = (actor.folder / (name + '.json')).write_bytes(encoded)
    if written != len(encoded):
        raise OSError('JSON capture was not fully written')
    return value


def _observe(actor, stage):
    source = (HERE / 'e11_t5_usage_canonical_observer.js').read_text()
    call = 'p.allowanceWindow(MINUTES)'
    source = source.replace('SESSION_CALL', call.replace('MINUTES', '300'))
    source = source.replace('WEEKLY_CALL', call.replace('MINUTES', '10080'))
    source = source.replace('STRING_CALL', call.replace('MINUTES', "'300'"))
    envelope = actor.command('evaluate', expression='JSON.stringify(' + source + ')')
    _retain(actor, stage + '-raw', {'observer': source, 'envelope': envelope})
    value = json.loads(envelope['reply']['value'])
    _retain(actor, stage, value)
    assert value['problems'] == [], "This boundary requires value['problems'] == []"
    assert all(
        envelope['ui'][key]
        for key in (
            'singleton_identity',
            'engine_parent',
            'cpp_ownership',
        )
    ), (
        "This boundary requires all((envelope['ui'][key] for key in "
        "('singleton_identity', 'engine_parent', 'cpp_ownership')))"
    )
    assert value['owner'] and value['imported_info'], (
        "This boundary requires value['owner'] and value['imported_info']"
    )
    return value


def _check_bundled_panel(actor):
    """The native probe shows the Panel of this checkout: its bundled copy has the same bytes."""
    read = (
        '(function(){const r=new XMLHttpRequest();'
        f"r.open('GET','qrc:/qt/qml/edi/{PANEL}',false);r.send();return r.responseText;}})()"
    )
    bundled = actor.command('evaluate', expression=read)['reply']['value']
    assert bundled.encode('utf-8') == (ROOT / PANEL).read_bytes(), (
        'The Panel bundled in the probe must match the selected source checkout'
    )


def _usage_ready(actor):
    actor.until(lambda _row: base.qml(actor, 'Session.assistant.usage.state') == 'ready')


def _open_usage(actor):
    actor.command('click', name='assistant.usage')
    actor.until(
        lambda _row: base.qml(actor, base.control_expression('assistant.usageDialog') + '.opened')
    )
    _usage_ready(actor)


def _check_selection(value, expected):
    assert value['usage'] == value['canonical'] and value['plain_projection'], (
        "This boundary requires value['usage'] == value['canonical'] and value['plain_projection']"
    )
    assert value['usage']['available'] and not value['usage']['stale'], (
        "This boundary requires value['usage']['available'] and (not value['usage']['stale'])"
    )
    assert value['usage']['state'] == 'ready' and not value['usage']['loading'], (
        "This boundary requires value['usage']['state'] == 'ready' and (not "
        "value['usage']['loading'])"
    )
    assert [row['id'] for row in value['usage']['buckets']] == expected['bucket_ids'], (
        "This boundary requires [row['id'] for row in value['usage']['buckets']] == "
        "expected['bucket_ids']"
    )
    for key in ('global', 'remaining', 'session_path', 'weekly_path', 'button', 'caption'):
        assert value[key] == expected[key], (
            'This boundary requires value[key] == expected[key]',
            key,
        )
    assert value['accessible'] == expected['caption'], (
        "This boundary requires value['accessible'] == expected['caption']"
    )
    assert value['independent_session'] and value['independent_weekly'], (
        "This boundary requires value['independent_session'] and value['independent_weekly']"
    )
    assert value['strict_string_duration'], (
        "This boundary requires value['strict_string_duration']"
    )
    rows = value['rows']
    assert [row['key'] for row in rows] == expected['descriptors'], (
        "This boundary requires [row['key'] for row in rows] == expected['descriptors']"
    )
    assert [row['percent'] for row in rows] == expected['percent'], (
        "This boundary requires [row['percent'] for row in rows] == expected['percent']"
    )
    descriptors = {
        'session': {'title': 'Session limit', 'minutes': 300, 'key': 'session'},
        'weekly': {'title': 'Weekly', 'minutes': 10080, 'key': 'weekly'},
    }
    assert [row['descriptor'] for row in rows] == [
        descriptors[key] for key in expected['descriptors']
    ], (
        "This boundary requires [row['descriptor'] for row in rows] == "
        "[descriptors[key] for key in expected['descriptors']]"
    )
    assert all(row['selected_member'] for row in rows), (
        "This boundary requires all((row['selected_member'] for row in rows))"
    )
    assert all(
        row['current']
        and row['visible']
        and row['percent_current']
        and row['reset_current']
        and row['reset'] == 'Reset unavailable'
        for row in rows
    ), (
        "This boundary requires all((row['current'] and row['visible'] and "
        "row['percent_current'] and row['reset_current'] and (row['reset'] == 'Reset "
        "unavailable') for row in rows))"
    )
    assert [row['sceneY'] for row in rows] == sorted(row['sceneY'] for row in rows), (
        "This boundary requires [row['sceneY'] for row in rows] == "
        "sorted((row['sceneY'] for row in rows))"
    )
    if rows:
        assert not value['status']['visible'], (
            "This boundary requires not value['status']['visible']"
        )
    else:
        assert value['status'] == {
            'visible': True,
            'text': 'Session and weekly usage were not reported.',
        }, (
            "This boundary requires value['status'] == {'visible': True, 'text': "
            "'Session and weekly usage were not reported.'}"
        )


def _check_account_projection(value, case, expected):
    # ADR-0015 account is a fixed typed value with all string members. Its two credential members
    # name a key, a token or a cloud provider, and stay empty for a signed-in account (ADR-0108).
    members = ('email', 'planType', 'credentialKind', 'credentialSource')
    public = {key: case['account'].get(key, '') for key in members}
    assert value['account'] == public and value['canonical_account'] == public, (
        'Required:  check account projection.'
    )
    for key in ('plan', 'plan_label'):
        assert value[key] == expected[key], (
            ('Required:  check account projection.'),
            key,
        )
    # The button names the provider (ADR-0108), and the Panel has no account initial.
    assert 'initial' not in value and value['connection'] == 'ChatGPT account', (
        'The account button names the provider of a signed-in account'
    )


# Regression pin: what the program calls an account without an e-mail; ADR-0108 gives no words.
NO_EMAIL = 'Earlier ChatGPT sign-in'
# The account's row in the dialog of ADR-0108: each text in sight, the chips of its tags included.
ACCOUNT_ROWS = """(function(){const all=testAppObjects.snapshot();
    const named=name=>all.filter(x=>Qt.isQtObject(x)&&x.objectName===name);
    const dialogs=named('assistant.accountDialog');
    const inDialog=item=>{for(let p=item;p;p=p.parent)
        if(dialogs.length===1&&p===dialogs[0].contentItem)return item.Window.window===window;
        return false;};
    const inside=(item,row)=>{for(let p=item;p;p=p.parent)if(p===row)return true;return false;};
    return named('assistant.accountRow').filter(inDialog).map(row=>({
        active:row.account.active,
        texts:all.filter(x=>Qt.isQtObject(x)&&typeof x.text==='string'&&x.text!==''&&
                x.textFormat!==undefined&&x.visible&&inside(x,row))
            .map(x=>({text:x.text,plain:x.textFormat===Text.PlainText}))}));})()"""


def _check_account_row(actor, expected):
    """The dialog shows one account, by its e-mail, its provider and its plan, as plain text."""
    envelope = actor.command('evaluate', expression='JSON.stringify(' + ACCOUNT_ROWS + ')')
    _retain(actor, 'account-visible-raw', envelope)
    rows = json.loads(envelope['reply']['value'])
    _retain(actor, 'account-visible', rows)
    assert [row['active'] for row in rows] == [True], 'The dialog lists the one signed-in account'
    texts = rows[0]['texts']
    email = expected['identity'] if '@' in expected['identity'] else NO_EMAIL
    assert texts[0] == {'text': email, 'plain': True}, (
        'The row names the account by its e-mail, letter for letter'
    )
    # A plan of separators alone has no name, and usage is shown only when the account reports it.
    tags = ['ChatGPT', expected['plan_label'].strip()]
    tags.append(expected['button'] if expected['global'] else '')
    in_use = [at for at, entry in enumerate(texts) if entry['text'].endswith(' · in use')]
    assert len(in_use) == 1, f'One grey line of the row says that the account is in use: {texts}'
    detail = in_use[0]
    assert [entry['text'] for entry in texts[1:detail]] == [tag for tag in tags if tag], (
        'The tags name the provider, the plan and the usage the account reports, and nothing else'
    )
    formatted = [entry['text'] for entry in texts[1:detail] if not entry['plain']]
    assert not formatted, f'The tags are shown letter for letter, as plain text: {formatted}'
    assert texts[detail] == {'text': 'your existing login · in use', 'plain': True}, (
        'The grey line says where the account comes from and that it is in use'
    )
    assert 'Remove from edi' in [entry['text'] for entry in texts[detail + 1 :]], (
        'A login shared with another tool is removed from edi, not signed out'
    )
    return envelope


def _account_display(actor, expected):
    actor.command('manual_key', key='escape')
    actor.until(
        lambda _row: (
            not base.qml(actor, base.control_expression('assistant.usageDialog') + '.visible')
        )
    )
    actor.command('click', name='assistant.connection')
    actor.until(
        lambda _row: base.qml(
            actor, base.control_expression('assistant.accountDialog') + '.opened'
        )
    )
    envelope = _check_account_row(actor, expected)
    assert not any(
        'NEVER_ACCOUNT_DISPLAY_269' in row['display']
        for row in envelope['ui']['texts']
        if row['visible']
    ), (
        "This boundary requires not any(('NEVER_ACCOUNT_DISPLAY_269' in "
        "row['display'] for row in envelope['ui']['texts'] if row['visible']))"
    )

    # The fixture owns opening Account and closes that modal through ordinary input.
    actor.command('manual_key', key='escape')
    actor.until(
        lambda _row: (
            not base.qml(actor, base.control_expression('assistant.accountDialog') + '.visible')
        )
    )


def _wire_proof(actor, case):
    wire = base._session_wire(actor)
    sent_path = actor.trace.with_suffix('.sent.jsonl')
    sent = [json.loads(line) for line in sent_path.read_text().splitlines()]
    _retain(actor, 'canonical-wire-proof', {'wire': wire, 'sent': sent})
    account_requests = [row for row in wire if row.get('method') == 'account/read']
    usage_requests = [row for row in wire if row.get('method') == 'account/rateLimits/read']
    assert account_requests and usage_requests, (
        'This boundary requires account_requests and usage_requests'
    )
    account_results = [
        row['result']
        for row in sent
        if row.get('id') == account_requests[0]['id'] and 'result' in row
    ]
    assert account_results == [{'account': case['account'], 'requiresOpenaiAuth': False}], (
        "This boundary requires account_results == [{'account': case['account'], "
        "'requiresOpenaiAuth': False}]"
    )
    assert any(
        row.get('id') in {request['id'] for request in usage_requests}
        and row.get('result') == case['usage']
        for row in sent
    ), (
        "This boundary requires any((row.get('id') in {request['id'] for request in "
        "usage_requests} and row.get('result') == case['usage'] for row in sent))"
    )
    if 'update' in case:
        assert any(
            row.get('id') in {request['id'] for request in usage_requests}
            and row.get('result') == case['update']
            for row in sent
        ), (
            "This boundary requires any((row.get('id') in {request['id'] for request "
            "in usage_requests} and row.get('result') == case['update'] for row in "
            'sent))'
        )
    assert not any(row.get('method') == 'turn/start' for row in wire), (
        "This boundary requires not any((row.get('method') == 'turn/start' for row in wire))"
    )


@pytest.mark.parametrize('case', CASES, ids=[case['id'] for case in CASES])
def test_original_canonical_usage_selection_account_and_visible_labels(
    main_actor, case, monkeypatch
):
    inputs = usage_observation_inputs()
    monkeypatch.setenv('QML_XHR_ALLOW_FILE_READ', '1')  # the probe reads its own bundled Panel
    actor = main_actor([[]])
    bind_usage_observation(actor, inputs)
    _check_bundled_panel(actor)
    base._session_configure(
        actor,
        session_fixture={'threads': [], 'page_size': 12},
        fixture_account_read_reply={'account': case['account'], 'requiresOpenaiAuth': False},
        fixture_usage_default_response={'result': case['usage']},
    )
    base.wait_positive_tab(actor, 'appBar.tab.project')
    actor.command('click', name='appBar.tab.project')
    actor.connect()
    _usage_ready(actor)
    _open_usage(actor)
    value = _observe(actor, 'initial-canonical-presentation')
    _check_selection(value, case['expected'])
    _check_account_projection(value, case, case['expected'])
    expected = case['expected']
    if 'update' in case:
        before = len(base._session_wire(actor, 'account/rateLimits/read'))
        base._session_configure(actor, fixture_usage_default_response={'result': case['update']})
        actor.command('refresh_usage')
        actor.until(
            lambda _row: len(base._session_wire(actor, 'account/rateLimits/read')) > before
        )
        _usage_ready(actor)
        value = _observe(actor, 'updated-canonical-presentation')
        expected = case['expected_update']
        _check_selection(value, expected)
        _check_account_projection(value, case, expected)
    _account_display(actor, expected)
    _wire_proof(actor, case)
    assert usage_observation_inputs() == inputs, 'The app stays the same file during the checks'
