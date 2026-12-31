# SPDX-License-Identifier: BSD-3-Clause
"""The assistant hears once, with the reason, of its change that edi took back after the answer."""

import json
import re
import shutil

import pytest

from tests.system.py.test_e11_t5_dev_native_integration import (  # noqa: F401 - pytest fixtures
    ROOT,
    frozen_actor_probe,
    main_actor,
    qml,
    tool_call,
)

WIDTH = 'experiment.instrument_profile.broad_gauss_w'


def width_of(actor):
    actor.command('inspect')
    rows = actor.last['ui']['project']['parameters']
    return next(row['value'] for row in rows if row['path'] == WIDTH)


def notices(actor):
    """The answers and message contexts sent to the assistant that name the change taken back."""
    texts = [json.dumps(row['result']) for row in actor.responses()]
    for line in actor.trace.read_text(encoding='utf-8').splitlines():
        row = json.loads(line)
        if row.get('method') == 'turn/start':
            texts.append(json.dumps(row))
    return [
        text
        for text in texts
        if 'broad_gauss_w' in text
        and re.search(r'undone|taken back|took .{0,40}back|went back', text)
        and 'has no Gaussian width' in text
    ]


def opened(main_actor, folder):  # noqa: F811 - the pytest fixture
    actor = main_actor([[]], show_actions=False)
    project = folder / 'project'
    shutil.copytree(ROOT / 'tests/fixtures/constraint_expressions/project', project)
    assert actor.command('open', path=str(project))['reply']['opened'], 'The project must open'
    actor.until(lambda row: not row['ui']['project']['calculating'])
    return actor, width_of(actor)


def ask(actor, calls, answers):
    if answers == len(calls):
        actor.configure_turns([calls])
        actor.connect()
    else:
        actor.append_turn(calls)
    actor.request('Next step.')
    actor.until(lambda row: len(actor.responses()) == answers and row['ui']['state'] == 'idle')


def change(value=-500.0):
    return tool_call('set_parameters', 'change', values=[{'path': WIDTH, 'value': value}])


def test_the_next_turn_names_the_change_taken_back_once(main_actor, tmp_path):  # noqa: F811 - the pytest fixture
    actor, before = opened(main_actor, tmp_path)
    ask(actor, [change()], 1)
    actor.until(lambda _row: 'The change was undone' in (qml(actor, 'Session.lastError') or ''))
    assert width_of(actor) == before, 'The change must have gone back'
    assert not notices(actor), 'Nothing was sent since, so the notice is still to come'
    actor.command('manual_key', key='escape')
    ask(actor, [tool_call('list_parameters', 'second')], 2)
    assert len(notices(actor)) == 1, (
        'The next turn must name the change that was taken back, with the reason, and only once'
    )
    ask(actor, [tool_call('list_parameters', 'third')], 3)
    assert len(notices(actor)) == 1, 'A later turn must not repeat the notice'


def test_a_later_answer_of_the_same_turn_names_the_change_taken_back_once(main_actor, tmp_path):  # noqa: F811 - the pytest fixture
    actor, before = opened(main_actor, tmp_path)
    later = [tool_call('inspect_project', f'later-{index}') for index in range(40)]
    ask(actor, [change(), *later], 41)
    assert width_of(actor) == before, 'The change must have gone back'
    assert len(notices(actor)) == 1, (
        'One later answer of the turn must name the change that was taken back, with the reason'
    )


def test_a_change_the_user_undoes_gives_no_notice(main_actor, tmp_path):  # noqa: F811 - the pytest fixture
    actor, before = opened(main_actor, tmp_path)
    ask(actor, [change(0.2)], 1)
    actor.until(lambda row: not row['ui']['project']['calculating'])
    assert width_of(actor) != before, 'The change of the assistant must be there'
    actor.command('undo')
    actor.until(lambda row: not row['ui']['project']['calculating'])
    assert width_of(actor) == before, 'The user takes the change back'
    ask(actor, [tool_call('list_parameters', 'second')], 2)
    texts = json.dumps([row['result'] for row in actor.responses()])
    assert not re.search(r'cannot be calculated|was undone|taken back', texts), (
        'The Undo of the user is no change edi took back, so the answer must not say so'
    )


def set_by_user(actor, value):
    """Set the width in the table of parameters, as the user does."""
    row = json.dumps(WIDTH)
    return qml(
        actor,
        '(function(){const t=Session.project.parameters;for(let i=0;i<t.count;i++){'
        f'if(t.text(i,"path")!=={row})continue;'
        f't.item(i,"parameter").value={value};return true;}}return false;}})()',
    )


def assert_past_not_present(actor, value_now):
    """The notice tells what happened; it must not give an earlier value as the present one."""
    found = notices(actor)
    assert len(found) == 1, 'The change that was taken back must be told once'
    notice = found[0]
    assert 'went back to' in notice, 'The notice must tell the going back as something past'
    for claim in re.findall(r'(?:now|present|currently)[^.]*?= *([-0-9.]+[0-9])', notice):
        assert float(claim) == pytest.approx(value_now), (
            f'The notice names {claim} as the present value, but the project holds {value_now}'
        )
    assert '-500' in notice, 'The notice must name the value that was tried'


def test_the_notice_stays_true_when_the_assistant_sets_the_value_again(main_actor, tmp_path):  # noqa: F811 - the pytest fixture
    actor, before = opened(main_actor, tmp_path)
    ask(actor, [change()], 1)
    actor.until(lambda _row: 'The change was undone' in (qml(actor, 'Session.lastError') or ''))
    assert width_of(actor) == before, 'The change must have gone back'
    actor.command('manual_key', key='escape')
    values = [{'path': WIDTH, 'value': before + 0.05}]
    again = tool_call('set_parameters', 'again', values=values)
    ask(actor, [again], 2)
    actor.until(lambda row: not row['ui']['project']['calculating'])
    assert width_of(actor) == pytest.approx(before + 0.05), 'The second change must stay'
    assert_past_not_present(actor, before + 0.05)


def test_the_notice_stays_true_when_the_user_corrects_the_value(main_actor, tmp_path):  # noqa: F811 - the pytest fixture
    actor, before = opened(main_actor, tmp_path)
    ask(actor, [change()], 1)
    actor.until(lambda _row: 'The change was undone' in (qml(actor, 'Session.lastError') or ''))
    actor.command('manual_key', key='escape')
    assert set_by_user(actor, before + 0.05), 'The user must be able to change the value'
    actor.until(lambda row: not row['ui']['project']['calculating'])
    assert width_of(actor) == pytest.approx(before + 0.05), 'The value of the user must stay'
    ask(actor, [tool_call('list_parameters', 'second')], 2)
    assert_past_not_present(actor, before + 0.05)


def test_a_request_after_a_change_taken_back_is_still_done(main_actor, tmp_path):  # noqa: F811 - the pytest fixture
    actor, before = opened(main_actor, tmp_path)
    ask(actor, [change()], 1)
    actor.until(lambda _row: 'The change was undone' in (qml(actor, 'Session.lastError') or ''))
    actor.command('manual_key', key='escape')
    wanted = before + 0.05
    request = f'Set the Gaussian width W to {wanted}.'
    actor.append_turn([change(wanted)])
    actor.request(request)
    actor.until(lambda row: len(actor.responses()) == 2 and row['ui']['state'] == 'idle')
    actor.until(lambda row: not row['ui']['project']['calculating'])
    assert width_of(actor) == pytest.approx(wanted), 'The change the user asked for must stay'

    rows = [json.loads(line) for line in actor.trace.read_text(encoding='utf-8').splitlines()]
    turn = [row for row in rows if row.get('method') == 'turn/start'][-1]
    parts = [part['text'] for part in turn['params']['input'] if part['type'] == 'text']
    assert request in parts, 'The words of the user must be a part of their own, unchanged'
    noticed = [index for index, text in enumerate(parts) if 'went back to' in text]
    assert len(noticed) == 1, 'The message must tell the change taken back, once'
    assert noticed[0] < parts.index(request), 'The words of the user must follow the notice'
    heading, *told = parts[noticed[0]].splitlines()
    assert len(told) == 1, 'The notice must be one line, so that its end is plain'
    assert re.search(r'\b(next|one) line\b', heading), (
        'The heading must say that it speaks of that one line, not of the words that follow it'
    )
