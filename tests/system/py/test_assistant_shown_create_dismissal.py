# SPDX-License-Identifier: BSD-3-Clause
"""A person's dismissal and the shown Create deadline have different outcomes."""

import json
import re
import time
from pathlib import Path

import pytest

from tests.system.py.test_e11_t5_dev_native_integration import (  # noqa: F401 - pytest fixtures
    frozen_actor_probe,
    main_actor,
    qml,
    tool_call,
)

NAME = 'typed_observation_notes'
DESCRIPTION = (
    'Diffraction notebook. Three observations from the same detector, entered in order.\n' * 14000
)
FORM = """
(() => {
    const form = testAppObjects.snapshot().find(
        item => item.objectName === "createProject.dialog");
    if (!form || !form.opened)
        return null;
    return {
        name: form.projectName,
        prefix: form.projectDescription.length,
        opened: form.opened,
        focus: window.activeFocusItem?.objectName
    };
})()
"""


def _begin(make_actor):
    call = tool_call('create_project', 'create-notebook', name=NAME, description=DESCRIPTION)
    actor = make_actor([[call]], show_actions=True)
    actor.connect()
    destination = Path(actor.last['ui']['environment']['documents_root']) / NAME
    assert not actor.last['ui']['project'], 'The fixture starts without a project'
    assert not destination.exists(), 'There is no pre-existing project folder'
    started = time.monotonic()
    actor.request('Create a project with all the notebook text supplied in the Description.')
    return actor, destination, started


def _typing(actor):
    def still_typing(_row):
        observed = qml(actor, FORM)
        return observed and (
            observed['name'] == NAME
            and observed['focus'] == 'createProject.description'
            and 0 < observed['prefix'] < len(DESCRIPTION)
        )

    actor.until(still_typing, seconds=30)
    observed = qml(actor, FORM)
    assert observed and 0 < observed['prefix'] < len(DESCRIPTION), (
        'The original dialog is still open with only a typed prefix when the action begins'
    )
    assert not actor.responses(), 'The current Create has not answered before the observed action'
    return observed


def _answer(actor):
    actor.until(
        lambda row: len(actor.responses()) == 1 and row['ui']['state'] == 'idle', seconds=85
    )
    response = actor.responses()[0]['result']
    return response['success'], json.loads(response['contentItems'][0]['text'])


@pytest.mark.parametrize('gesture', ['outside', 'escape', 'cancel'])
def test_user_dismisses_shown_create_during_description(main_actor, gesture):  # noqa: F811
    actor, destination, _started = _begin(main_actor)
    _typing(actor)
    if gesture == 'outside':
        # The Project tab in the main toolbar is above the centred form.
        actor.command('click', name='appBar.tab.project')
    elif gesture == 'escape':
        actor.command('manual_key', key='escape')
    else:
        # This dialog shows only OK. Exercise the standard public Reject action of this showing.
        cancelled = qml(
            actor,
            """(() => {
                const form = testAppObjects.snapshot().find(
                    item => item.objectName === "createProject.dialog" && item.opened);
                if (!form) return false;
                form.reject();
                return true;
            })()""",
        )
        assert cancelled, 'The original open Create receives its standard cancellation action'
    success, answer = _answer(actor)
    assert qml(actor, FORM) is None, 'The original Create dialog closes'
    assert not actor.last['ui']['project'], 'Dismissed Create leaves no current project'
    assert not destination.exists(), 'Dismissed Create writes no project folder'
    assert not success, 'The real reply refuses a Create the user closed'
    message = answer.get('message', '')
    assert re.search(r'\b(?:closed|cancelled|dismissed)\b', message, re.IGNORECASE), (
        'The real reply explains that the Create dialog was dismissed: ' + message
    )
    assert not re.search(r'\b(?:timed out|did not answer|deadline)\b', message, re.IGNORECASE), (
        'The reply does not present a dismissal as a deadline: ' + message
    )


def test_shown_create_deadline_still_creates_the_requested_project(main_actor):  # noqa: F811
    actor, destination, started = _begin(main_actor)
    _typing(actor)
    success, answer = _answer(actor)
    assert success and answer.get('saved') is True, (
        'A genuine showing timeout still saves the project'
    )
    message = answer.get('message', '')
    bound = re.search(r'createProject\.description did not answer within (10|45) s', message)
    assert bound, 'The real reply names the Description timeout and its bound: ' + message
    assert time.monotonic() - started >= int(bound[1]), (
        'The actual showing reached the deadline disclosed in the reply'
    )
    assert actor.last['ui']['project']['name'] == NAME, 'The requested project becomes current'
    kept_description = qml(actor, 'Session.project.description') == DESCRIPTION
    assert kept_description, 'The actual resulting project has the whole authored Description'
    assert (destination / 'project.edi').is_file(), (
        'The ordinary project writer leaves real metadata'
    )
