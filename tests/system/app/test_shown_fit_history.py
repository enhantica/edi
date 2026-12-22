"""Undo and Redo for a fit the user watches in the native app."""

import json
import shutil

import pytest

from tests.fixtures.assistant_sequence.finish_rule_projects import finish_rule_project
from tests.system.app import test_visible_staged_fit as shown
from tests.system.py import test_e11_t5_dev_native_integration as native

# Leave one slot for the fit under the 20-entry limit in ADR-0149.
LONG_HISTORY = 19
STOP_AFTER_STAGE_UNDO = """
    named('appBar.button.undo').clicked.connect(() => {
        if (!watch.log.clicks.length || watch.log.stop)
            return;
        Qt.callLater(() => {
            const stop = named('assistant.stopVisibleAction');
            if (!stop || !stop.visible || !stop.enabled)
                return;
            watch.log.stop = {fits: watch.log.clicks.length, afterStageUndo: true};
            stop.clicked();
        });
    });
"""


def history(actor):
    return native.qml(
        actor,
        """(() => {
            const p = Session.project;
            return {title: p.title, modified: p.modified, undo: p.canUndo, redo: p.canRedo};
        })()""",
    )


def title(actor, value):
    assert native.qml(
        actor, f'(() => {{ Session.project.title = {json.dumps(value)}; return true; }})()'
    ), 'Create a user history entry through the project title editor'
    assert history(actor)['title'] == value, 'Each authored title must become the current project'


def step(actor, direction):
    assert history(actor)[direction], f'The user must still be able to press {direction}'
    actor.command('click', name=f'appBar.button.{direction}')
    actor.until(lambda row: not row['ui']['project']['calculating'])


def seed_history(actor, count, *, modified, redo=False):
    titles = [history(actor)['title'], *(f'User edit {n + 1}' for n in range(count))]
    for value in titles[1:]:
        title(actor, value)
    if not modified:
        assert actor.command('save')['reply']['saved'], 'Save the starting revision in the app'
    if redo:
        title(actor, 'Earlier redo branch')
        step(actor, 'undo')
    start = history(actor)
    assert (start['title'], start['modified'], start['undo'], start['redo']) == (
        titles[-1],
        modified,
        True,
        redo,
    ), 'The starting revision must have the intended modified mark and history branches'
    return titles


def science(actor):
    snapshot = native.qml(actor, shown.FINAL_SNAPSHOT)
    return {name: snapshot[name] for name in ('values', 'free', 'relations')}


def playback_idle(actor):
    return shown.await_playback(
        actor,
        lambda host: (
            host.command('messages_probe')['ui']['state'] == 'idle'
            and native.qml(host, '!Session.project.calculating && !Session.project.fit.running')
        ),
    )


def check_older_steps(actor, titles):
    for value in reversed(titles[:-1]):
        step(actor, 'undo')
        assert history(actor)['title'] == value, (
            'Each earlier user Undo returns the next original title in order'
        )
    assert not history(actor)['undo'], 'Playback leaves no extra step beneath the user edits'


@pytest.mark.parametrize('modified', [False, True], ids=['clean', 'modified'])
@pytest.mark.parametrize('ending', ['accepted', 'hand-back', 'long'])
def test_kept_shown_fit_is_one_reversible_edit(tmp_path, modified, ending):
    if ending == 'hand-back':
        project, subset = finish_rule_project(tmp_path, 'stage-ceiling'), None
    elif ending == 'long':
        project, subset = shown.mixed_site_project(tmp_path), [*shown.PROFILE, shown.LA_ADP]
    else:
        project, subset = shown.fitted_project(tmp_path), [shown.SCALE, shown.BACKGROUND]
    with shown.shown_fit(tmp_path, project, subset) as actor:
        titles = seed_history(actor, LONG_HISTORY if ending == 'long' else 2, modified=modified)
        assert native.qml(actor, shown.WATCH), 'Observe the native project through the shown fit'
        before, start = science(actor), history(actor)
        shown.submit(actor)
        outcome = shown.settle(actor)
        playback_idle(actor)
        report = shown.fit_report(outcome)
        expected = 'handed_back' if ending == 'hand-back' else 'completed'
        assert outcome.get('adopted') and report['status'] == expected, (
            'The test must reach the requested ending and keep a real fit'
        )
        if ending == 'long':
            trace = native.qml(actor, shown.LOG)
            assert (
                len(trace['clicks']) > 2 and science(actor)['relations'] != before['relations']
            ), 'The long case must exercise several shown fits and a kept relation'
        fitted, finish = science(actor), history(actor)
        assert fitted != before and finish['modified'], (
            'Adoption must publish changed project contents and mark them modified'
        )
        step(actor, 'undo')
        assert science(actor) == before, (
            'One Undo restores the original values, flags and relations'
        )
        assert history(actor) == {**start, 'redo': True}, (
            'One Undo reconnects to the original revision and its saved or modified mark'
        )
        step(actor, 'redo')
        assert science(actor) == fitted and history(actor) == finish, (
            'One Redo restores the complete adopted fit and marks it modified again'
        )
        step(actor, 'undo')
        check_older_steps(actor, titles)


@pytest.mark.parametrize('modified', [False, True], ids=['clean', 'modified'])
@pytest.mark.parametrize('ending', ['stop', 'refusal', 'stop-after-undo'])
def test_discarded_shown_fit_leaves_history_and_redo_intact(tmp_path, modified, ending):
    if ending == 'refusal':
        project = tmp_path / 'project'
        shutil.copytree(shown.ROOT / 'tests/fixtures/fit_quality/uncertainty', project)
        subset, interrupt = shown.PROFILE, ''
    else:
        project = shown.fitted_project(tmp_path)
        subset = [shown.SCALE, shown.BACKGROUND]
        interrupt = (
            STOP_AFTER_STAGE_UNDO if ending == 'stop-after-undo' else shown.STOP_ON_PRESSED_FIT
        )
    with shown.shown_fit(tmp_path, project, subset) as actor:
        titles = seed_history(actor, 2, modified=modified, redo=True)
        observer = shown.WATCH.replace('return true;', f'{interrupt}\nreturn true;')
        assert native.qml(actor, observer), 'Observe the shown fit and the requested interruption'
        before, start = science(actor), history(actor)
        shown.submit(actor)
        if ending == 'refusal':
            outcome = shown.settle(actor)
            assert not outcome.get('adopted') and shown.fit_report(outcome).get('fits'), (
                'Refusal must follow an actual trial with no accepted result'
            )
        else:
            shown.await_playback(actor, shown.stop_has_settled)
        playback_idle(actor)
        trace = native.qml(actor, shown.LOG)
        assert trace['clicks'], 'The shown sequence must have reached a real Fit press'
        if interrupt:
            stop = trace.get('stop', {})
            assert stop.get('fits') == len(trace['clicks']), (
                'The requested Stop must be sent before another visible Fit press'
            )
            if ending == 'stop-after-undo':
                assert stop.get('afterStageUndo'), (
                    'Stop must follow the rejected stage toolbar Undo'
                )
        assert science(actor) == before and history(actor) == start, (
            'Stop or refusal restores the original contents, modified mark and history branches'
        )
        step(actor, 'redo')
        assert history(actor)['title'] == 'Earlier redo branch' and science(actor) == before, (
            'The only Redo is the user entry that existed before the shown fit'
        )
        assert not history(actor)['redo'], 'The discarded fit cannot be redone'
        step(actor, 'undo')
        assert history(actor) == start and science(actor) == before, (
            'Taking back the prior user entry returns directly to the starting revision'
        )
        check_older_steps(actor, titles)
