"""An open assistant trial refuses ordinary edits without changing reachable history."""

import pytest

from tests.integration.app.test_assistant_candidate_boundaries import TRIAL_PATH, call
from tests.integration.app.test_assistant_misfit_workflow import actor_in, replies, send
from tests.integration.app.test_assistant_trial_ownership import parameter_edit, stop, submit_held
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


def check_trial_refusal(folder, edits):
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
        # Every edit is answered after its own calculation, about 0.7 s each, so 22 of them take
        # longer than the usual ten seconds. The wait ends with the last answer.
        submit_held(actor, turn, f'trial-value-{edits - 1}', seconds=10 + 2 * edits)
        assert state(actor)['value'] == TRIAL_VALUE, (
            'The first action changes a separate coefficient before the later edits'
        )
        for operation in ['trial-witness', *(f'trial-value-{index}' for index in range(edits))]:
            assert replies(actor)[operation]['success'], (
                'Each of the independent assistant edit actions must reach the open trial'
            )
        before = native.qml(actor, 'Session.project.description')
        prepared = state(actor)
        refusal = native.qml(
            actor,
            '(function(){const p=Session.project;p.description="Ordinary edit";'
            'return {description:p.description,reason:p.lastError};})()',
        )
        assert refusal['description'] == before, (
            'The refused ordinary edit leaves the project description unchanged'
        )
        assert 'The assistant is trying a change' in refusal['reason'], (
            'The refusal explains that an assistant trial holds the project'
        )
        assert 'Let it finish or press Stop before editing' in refusal['reason'], (
            'The refusal tells the user how to regain the edit controls'
        )
        assert state(actor) == prepared, 'Refusal leaves the open trial and history intact'
        stop(actor)
        actor.until(lambda row: not row['ui']['project']['calculating'])
        assert state(actor) == opening, 'Stop returns to the fit accepted before the trial'
        description = native.qml(
            actor,
            '(function(){const p=Session.project;p.description="Ordinary edit";'
            'return p.description;})()',
        )
        assert description == 'Ordinary edit', 'The same description edit succeeds after Stop'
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
        'whole': check_trial_refusal(root / 'whole', 2),
        'trimmed': check_trial_refusal(root / 'trimmed', 22),
    }


@pytest.mark.parametrize('trial', ['whole', 'trimmed'])
def test_open_trial_refuses_description_edit_and_preserves_history(trial_histories, trial):
    opening, accepted, undone, bottom, redone = trial_histories[trial]
    assert opening['outcome'], 'The trial starts from the state of a real accepted fit'
    assert undone and undone[0] == (opening | {'redo': True}), (
        'Undo reaches the accepted fit and makes the ordinary description edit redoable'
    )
    assert redone and redone[-1] == accepted, (
        'Redo returns to the state created by the ordinary edit after Stop'
    )
    assert not bottom['undo'], 'Traversal stops at the actual oldest retained state'
    assert all(item['value'] != TRIAL_VALUE for item in [*undone, *redone]), (
        'No revision can reconnect to the rejected trial coefficient'
    )
    assert bottom['value'] == SAVED_VALUE and not bottom['modified'] and not bottom['outcome'], (
        'The ordinary history still reaches the saved state before the older fit'
    )
