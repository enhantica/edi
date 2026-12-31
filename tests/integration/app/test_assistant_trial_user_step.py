# SPDX-License-Identifier: BSD-3-Clause
"""A refused fit of the assistant takes back its own trial and never a step of the user."""

import pytest

from tests.integration.app.test_assistant_candidate_boundaries import (
    TRIAL_PATH,
    call,
    setup_trial,
)
from tests.integration.app.test_assistant_misfit_workflow import actor_in, replies, send
from tests.integration.app.test_assistant_review_receipts import fit_record
from tests.integration.app.test_assistant_trial_retirement import MANUAL_VALUE, manual_value_edit
from tests.system.py import test_e11_t5_dev_native_integration as native

COVER_UNDO = """(function(){
  const undo = CONTROL;
  const root = window.contentItem;
  const area = "import QtQuick; MouseArea { z: 1000000; hoverEnabled: true }";
  const cover = Qt.createQmlObject(area, root);
  const at = undo.mapToItem(root, 0, 0);
  cover.x = at.x; cover.y = at.y; cover.width = undo.width; cover.height = undo.height;
  return cover.width > 0 && cover.height > 0;
})()""".replace('CONTROL', native.control_expression('appBar.button.undo'))


def value_of(record, path=TRIAL_PATH):
    return next(row['value'] for row in record['parameters'] if row['path'] == path)


@pytest.mark.parametrize('trial', ['none', 'after'])
@pytest.mark.parametrize('show_actions', [False, True], ids=['off', 'on'])
def test_a_refused_fit_keeps_the_step_the_user_made_before(tmp_path, show_actions, trial):
    actor = actor_in(tmp_path / 'actor', [[call('run_fit', 'accepted-fit')]])
    try:
        send(actor, 1)
        accepted = fit_record(actor)
        assert replies(actor)['accepted-fit']['value'].get('adopted'), (
            'The first fit of the assistant must be accepted'
        )
        assert manual_value_edit(actor) == MANUAL_VALUE, 'The user changes a value after the fit'
        edited = fit_record(actor)
        turn = setup_trial(accepted, 'refusal')
        if trial == 'none':
            turn = turn[:1]
        actor.append_turn(turn)
        send(actor, 2)
        assert replies(actor)['candidate-flags']['success'], (
            'The assistant must be able to clear every Free box after the step of the user'
        )
        actor.command('show_actions', enabled=show_actions)
        actor.append_turn([call('run_fit', 'refused-fit')])
        send(actor, 3)
        assert not replies(actor)['refused-fit']['success'], (
            'A fit with nothing free must be refused'
        )
        after = fit_record(actor)
        assert value_of(after) == MANUAL_VALUE == value_of(edited), (
            'The value the user set before must stay after the refused fit of the assistant'
        )
        assert value_of(accepted) != MANUAL_VALUE, (
            'The accepted fit must hold another value, or the test proves nothing'
        )
    finally:
        actor.close()


@pytest.mark.parametrize('show_actions', [False, True], ids=['off', 'on'])
def test_a_refused_fit_leaves_everything_after_an_edit_of_the_user_in_between(
    tmp_path, show_actions
):
    actor = actor_in(tmp_path / 'actor', [[call('run_fit', 'accepted-fit')]])
    try:
        send(actor, 1)
        accepted = fit_record(actor)
        actor.append_turn(setup_trial(accepted, 'refusal'))
        send(actor, 2)
        changed = fit_record(actor)
        assert changed != accepted, 'The assistant must have changed the project'
        assert manual_value_edit(actor) == MANUAL_VALUE, (
            'The user changes a value after the changes of the assistant'
        )
        edited = fit_record(actor)
        assert edited != changed, 'The step of the user must be in the project'
        actor.command('show_actions', enabled=show_actions)
        actor.append_turn([call('run_fit', 'refused-fit')])
        send(actor, 3)
        answer = replies(actor)['refused-fit']
        assert not answer['success'], 'A fit with nothing free must be refused'
        assert fit_record(actor) == edited, (
            'After a step of the user the refused fit must leave the whole project as it is'
        )
        assert answer['value'].get('accepted_restored') is not True, (
            'The answer must not say that the accepted project came back'
        )
    finally:
        actor.close()


def test_a_refused_fit_says_so_when_undo_cannot_be_clicked(tmp_path):
    actor = actor_in(tmp_path / 'actor', [[call('run_fit', 'accepted-fit')]])
    try:
        send(actor, 1)
        accepted = fit_record(actor)
        actor.append_turn(setup_trial(accepted, 'refusal'))
        send(actor, 2)
        changed = fit_record(actor)
        assert changed != accepted, 'The assistant must have changed the project'
        actor.command('show_actions', enabled=True)
        covered = native.qml(actor, COVER_UNDO)
        assert covered, 'An area of the test must lie over the Undo button'
        actor.append_turn([call('run_fit', 'refused-fit')])
        actor.connect()
        actor.request('Fit again.')
        actor.until(
            lambda row: 'refused-fit' in replies(actor) and row['ui']['state'] == 'idle',
            visible_progress=True,
            seconds=70,
        )
        answer = replies(actor)['refused-fit']
        assert not answer['success'], 'A fit with nothing free must be refused'
        assert answer['value'].get('accepted_restored') is False, (
            f'The answer must say that the accepted project did not come back: {answer}'
        )
        assert 'undo_fit' in answer['value'].get('message', ''), (
            'The answer must name the way to go back'
        )
        assert fit_record(actor) == changed, 'Without the click the changes must stay'
    finally:
        actor.close()
