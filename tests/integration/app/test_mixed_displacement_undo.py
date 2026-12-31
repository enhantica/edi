"""Assistant Undo of a saved mixed constraint. Waiting for the Crysta pin to include ef216ef2e."""

import os
from pathlib import Path

from tests.integration.app.test_assistant_misfit_workflow import replies, send

from tests.fixtures.constraint_expressions.project import mixed_saved_fit
from tests.system.py import test_e11_t5_dev_native_integration as native

ROOT = Path(__file__).resolve().parents[3]


def saved_state(actor, folder):
    history = native.qml(
        actor,
        '(function(){const p=Session.project;return [p.canUndo,p.canRedo,p.undoLabel,p.redoLabel,'
        'p.modified,p.fit.canUndo,p.fit.iterations,p.analysis.fitStart.count,p.analysis.text.text];})()',
    )
    project = actor.last['ui']['project']
    science = {
        key: project[key] for key in ('parameters', 'aliases', 'constraints', 'backgrounds')
    }
    disk = {path.relative_to(folder): path.read_bytes() for path in folder.rglob('*.edi')}
    return history, science, disk


def test_assistant_refuses_undo_of_the_saved_mixed_constraint(tmp_path):
    folder = tmp_path / 'actor'
    saved = mixed_saved_fit(folder / 'project')
    binary = Path(
        os.environ.get(
            'EDI_ASSISTANT_UI_PROBE',
            ROOT / 'build/app/assistant-ui-probe/assistant_real_owner_probe',
        )
    )
    assert binary.is_file(), 'Assistant Undo must use the built native window and tool channel'
    actor = native.MainActor(
        binary, folder, {'turns': [[native.tool_call('undo_fit', 'old-fit-undo')]]}, True
    )
    try:
        assert actor.command('open', path=str(saved))['reply']['opened'], (
            'The desktop opens the old mixed project with its saved fit still present'
        )
        actor.until(lambda row: not row['ui']['project']['calculating'])
        before = saved_state(actor, saved)
        history = before[0]
        assert history[0] and not history[1] and history[5] and history[7] == 1, (
            'The opened old fit must offer a real Undo with one saved start'
        )
        assert history[6] == '7', 'The fixture must open with its authored saved fit result'
        send(actor, 1)
        reply = replies(actor)['old-fit-undo']
        outcome = reply['value']
        assert (
            not reply['success']
            and outcome['status'] == 'refused'
            and outcome['applied'] is False
            and outcome['steps_completed'] == 0
        ), 'The real assistant reaches the saved fit but refuses before applying Undo'
        assert outcome['message'] == (
            'To undo the saved fit, first repair the constraint that does not hold, or switch it '
            'off and correct the values it set. Then save the project and open it again. '
            'Undo restores only the start values the file holds.'
        ), 'The assistant returns the same saved-fit repair instructions as the desktop dialog'
        assert saved_state(actor, saved) == before, (
            'Assistant refusal leaves the saved fit, parameters, history and files intact'
        )
    finally:
        actor.close()
