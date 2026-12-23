"""A trimmed assistant trial cannot reconnect to an older saved revision."""

import pytest

from tests.integration.app.test_assistant_candidate_boundaries import TRIAL_PATH, call
from tests.integration.app.test_assistant_misfit_workflow import actor_in, replies, send
from tests.integration.app.test_assistant_trial_ownership import parameter_edit, submit_held
from tests.system.py import test_e11_t5_dev_native_integration as native

WITNESS = 'experiments[bank].background[1].coef'
SAVED_VALUE = 4.0
TRIAL_VALUE = 12.875


def state(actor):
    return native.qml(
        actor,
        '(function(){const p=Session.project,t=p.parameters;'
        'let value=null;for(let i=0;i<t.count;++i){'
        f'if(t.text(i,"path")==="{WITNESS}")value=t.item(i,"parameter").value;'
        '}return {value:value,modified:p.modified,undo:p.canUndo,'
        'redo:Boolean(p.canRedo),outcome:p.fit.outcome};})()',
    )


def traverse(actor, direction):
    states = []
    for _ in range(20):
        if not state(actor)[direction]:
            break
        native.qml(actor, f'Session.project.{direction}()')
        actor.until(lambda row: not row['ui']['project']['calculating'])
        states.append(state(actor))
    return states


def take_over_trial(folder, edits):
    actor = actor_in(folder, [[call('run_fit', 'accepted-fit')]])
    try:
        saved = state(actor)
        assert saved['value'] == SAVED_VALUE and not saved['modified'], (
            'The project opens with the committed first background coefficient and a clean mark'
        )
        send(actor, 1)
        assert replies(actor)['accepted-fit']['value'].get('adopted'), (
            'An actual adopted fit separates the saved revision from the trial'
        )
        opening = state(actor)
        turn = [parameter_edit('trial-witness', WITNESS, TRIAL_VALUE)]
        turn.extend(
            parameter_edit(f'trial-value-{index}', TRIAL_PATH, 18.25 + index / 16)
            for index in range(edits)
        )
        submit_held(actor, turn, f'trial-value-{edits - 1}')
        assert state(actor)['value'] == TRIAL_VALUE, (
            'The first action changes a separate coefficient before the later edits'
        )
        for operation in ['trial-witness', *(f'trial-value-{index}' for index in range(edits))]:
            assert replies(actor)[operation]['success'], (
                'Each of the independent assistant edit actions must reach the open trial'
            )
        description = native.qml(
            actor,
            '(function(){const p=Session.project;p.description="Ordinary takeover";'
            'return p.description;})()',
        )
        if description != 'Ordinary takeover':
            return opening, description, [], state(actor), []
        actor.until(lambda row: not row['ui']['project']['calculating'])
        accepted = state(actor)
        undone = traverse(actor, 'undo')
        bottom = state(actor)
        redone = traverse(actor, 'redo')
        return opening, accepted, undone, bottom, redone
    finally:
        actor.close()


@pytest.fixture(scope='module')
def trial_histories(tmp_path_factory):
    root = tmp_path_factory.mktemp('trial-edit-history')
    return {
        'whole': take_over_trial(root / 'whole', 2),
        'trimmed': take_over_trial(root / 'trimmed', 22),
    }


@pytest.mark.parametrize('trial', ['whole', 'trimmed'])
def test_taking_over_a_trial_preserves_the_reachable_revision_chain(trial_histories, trial):
    opening, accepted, undone, bottom, redone = trial_histories[trial]
    assert opening['outcome'], 'The trial starts from the state of a real accepted fit'
    assert isinstance(accepted, dict), 'The ordinary edit commits and takes over the open trial'
    assert undone and redone and redone[-1] == accepted, (
        'Undo and Redo traverse the retained trial and return to the accepted state'
    )
    assert not bottom['undo'], 'Traversal stops at the oldest retained state'
    if trial == 'trimmed':
        assert bottom['value'] == TRIAL_VALUE, 'The trimmed coefficient step cannot be undone'
        assert all(state['modified'] for state in [*undone, *redone]), (
            'No retained state after trimming can claim the earlier saved revision'
        )
    else:
        assert (
            bottom['value'] == SAVED_VALUE and not bottom['modified'] and not bottom['outcome']
        ), 'An untrimmed trial reaches the actual saved state before the older fit'
