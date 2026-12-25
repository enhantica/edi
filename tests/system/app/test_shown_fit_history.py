"""Undo and Redo for a fit the user watches in the native app."""

import json
import re
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.finish_rule_projects import finish_rule_project
from tests.fixtures.project_save.reference import declared_rule, saved_triplet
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


def parameter_rows(actor):
    return native.qml(
        actor,
        """(() => {
            const table = Session.project.parameters;
            return Array.from({length: table.count}, (_, i) => table.item(i, 'parameter'))
                .map(item => ({path: item.path, name: item.fullName, value: item.value,
                               su: item.hasUncertainty ? item.uncertainty : null,
                               free: item.free}));
        })()""",
    )


def as_saved(actor, project):
    """The open model with the digits its file keeps.

    A value whose uncertainty the file states ends at that uncertainty's last digit. The file
    states it for a free value and for one a declared relation defines.
    The position of a background point is a setting, not a parameter, and is written exactly.
    """
    model = science(actor)
    aliases = dict(model['relations']['aliases'])
    defined = {aliases[text.split('=')[0].strip()] for text in model['relations']['enabled']}
    rows = parameter_rows(actor)
    rule = declared_rule(project)
    saved = {
        row['path']: saved_triplet(
            row['value'], row['su'], row['free'] or row['name'] in defined, rule
        )
        for row in rows
    }
    values = {path: triplet[0] for path, triplet in saved.items()}
    for row in rows:
        if re.search(r'\.background\[[^]]+\]\.position$', row['path']):
            values[row['path']] = row['value']
    assert values.keys() == model['values'].keys(), 'Read every parameter of the open model'
    return {**model, 'values': values, 'su': {path: row[1] for path, row in saved.items()}}


def check_reopened_science(actor, expected):
    actual = science(actor)
    assert actual['values'] == pytest.approx(expected['values'], rel=1e-9, abs=1e-12), (
        'The reopened project must retain the saved model at file precision'
    )
    su = {row['path']: row['su'] for row in parameter_rows(actor)}
    assert su == pytest.approx(expected['su'], rel=1e-9, abs=1e-12), (
        'The reopened project must retain the uncertainties at file precision'
    )
    assert actual['free'] == expected['free'] and actual['relations'] == expected['relations'], (
        'Save and reopen must preserve Free flags and complete relations'
    )


def reopen(actor, project):
    assert native.qml(
        actor,
        """(() => {
            const watch = testAppObjects.snapshot()
                .find(item => item.objectName === 'fitSequenceObserver');
            if (!watch)
                return false;
            watch.destroy();
            return true;
        })()""",
    ), 'Release the observer that holds the old project models before opening again'
    assert actor.command('open', path=str(project))['reply']['opened'], (
        'Open the saved project again through the normal desktop path'
    )
    actor.until(lambda row: not row['ui']['project']['calculating'])
    assert native.qml(actor, shown.WATCH), 'Read the reopened project through its live models'
    assert not history(actor)['redo'], (
        'Opening a saved project must not revive discarded Redo entries'
    )


def check_older_steps(actor, titles):
    for value in reversed(titles[:-1]):
        step(actor, 'undo')
        assert history(actor)['title'] == value, (
            'Each earlier user Undo returns the next original title in order'
        )
    assert not history(actor)['undo'], 'Playback leaves no extra step beneath the user edits'


def hand_back_project(folder):
    """The project whose magnetic stage reaches its limit, with its estimated background free.

    The example is in auto mode without a recorded estimate, so opening it replaces its free
    background points with fixed ones, and the sequence then settles. With the estimate recorded,
    opening it keeps the points free.
    """
    project = edi.Project.load(str(finish_rule_project(folder, 'stage-ceiling')))
    project.calculate()
    for point in project.experiments['d20'].background:
        point.intensity.free = True
    prepared = folder / 'hand-back'
    project.save_as(str(prepared))
    return prepared


@pytest.mark.parametrize('modified', [False, True], ids=['clean', 'modified'])
@pytest.mark.parametrize('ending', ['accepted', 'hand-back', 'long'])
def test_kept_shown_fit_is_one_reversible_edit(tmp_path, modified, ending):
    if ending == 'hand-back':
        project, subset = hand_back_project(tmp_path), None
    elif ending == 'long':
        project, subset = shown.mixed_site_project(tmp_path), [*shown.PROFILE, shown.LA_ADP]
    else:
        project, subset = shown.fitted_project(tmp_path), [shown.SCALE, shown.BACKGROUND]
    with shown.shown_fit(tmp_path, project, subset) as actor:
        titles = seed_history(actor, LONG_HISTORY if ending == 'long' else 2, modified=modified)
        assert native.qml(actor, shown.WATCH), 'Observe the native project through the shown fit'
        before, start = science(actor), history(actor)
        before_file = as_saved(actor, project)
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
        fitted_file = as_saved(actor, project)
        assert actor.command('save')['reply']['saved'], 'Save the user edits and the adopted fit'
        step(actor, 'undo')
        check_older_steps(actor, titles)
        reopen(actor, project)
        assert history(actor)['title'] == titles[-1], 'The saved title belongs to the user'
        check_reopened_science(actor, fitted_file)
        step(actor, 'undo')
        # The file holds what each value and uncertainty started from, not the earlier Free
        # boxes and relations (ADR-0149), so those stay as they were saved.
        kept = {name: fitted_file[name] for name in ('free', 'relations')}
        check_reopened_science(actor, {**before_file, **kept})
        assert not history(actor)['undo'], 'Only the last kept fit is reconstructed on open'
        step(actor, 'redo')
        check_reopened_science(actor, fitted_file)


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
        if modified:
            assert actor.command('save')['reply']['saved'], 'Save only the user changes'
            start = {**start, 'modified': False}
        step(actor, 'redo')
        assert history(actor)['title'] == 'Earlier redo branch' and science(actor) == before, (
            'The only Redo is the user entry that existed before the shown fit'
        )
        assert not history(actor)['redo'], 'The discarded fit cannot be redone'
        step(actor, 'undo')
        assert history(actor) == start and science(actor) == before, (
            'Taking back the prior user entry returns directly to the starting revision'
        )
        before_file = as_saved(actor, project)
        check_older_steps(actor, titles)
        reopen(actor, project)
        assert history(actor)['title'] == titles[-1], 'Reopening keeps the last saved user title'
        check_reopened_science(actor, before_file)
        assert not history(actor)['undo'], 'A discarded fit must not be reconstructed on open'


EDIT_NEW_RELATION = """
    const {constraints} = project.analysis;
    const startingCount = constraints.count;
    constraints.countChanged.connect(() => Qt.callLater(() => {
        if (watch.log.relationEdit || constraints.count <= startingCount)
            return;
        const row = constraints.count - 1;
        const editor = named('constraint.expression.' + row);
        if (!editor || !editor.visible)
            return;
        const original = constraints.text(row, 'expression');
        const wanted = original + ' + 0.125';
        watch.log.relationEdit = {original, wanted, live: snapshot().relations};
        watch.log.relationEdit.accepted = constraints.setText(row, 'expression', wanted);
    }));
"""


def test_editing_a_playback_relation_preserves_its_dependencies_and_history(tmp_path):
    project = shown.stage_rule_project(tmp_path, 'ceb6-full')
    subset = [
        'experiment.linked_structures[ceb6].scale',
        'experiment.linked_structures[ceb6_55_360].scale',
    ]
    with shown.shown_fit(tmp_path, project, subset) as actor:
        titles = seed_history(actor, 1, modified=True)
        observer = shown.WATCH.replace('return true;', f'{EDIT_NEW_RELATION}\nreturn true;')
        assert native.qml(actor, observer), (
            'Follow the relation editor on its actual Constraints page'
        )
        before = science(actor)
        shown.submit(actor)
        outcome = shown.settle(actor)
        playback_idle(actor)
        edit = native.qml(actor, shown.LOG).get('relationEdit')
        assert edit and edit['original'] in edit['live']['enabled'], (
            'The user must attempt an expression edit on a newly generated, enabled relation'
        )
        final = science(actor)
        expected = edit['wanted'] if edit['accepted'] else edit['original']
        if edit['accepted'] or outcome.get('adopted'):
            assert expected in final['relations']['enabled'], (
                'The accepted expression must remain, or the kept fit must retain its original tie'
            )
            aliases = dict(final['relations']['aliases'])
            original_aliases = dict(edit['live']['aliases'])
            dependencies = (
                set(re.findall(r'[A-Za-z_]\w*', edit['original'])) & original_aliases.keys()
            )
            assert dependencies and all(
                aliases.get(name) == original_aliases[name] for name in dependencies
            ), 'A surviving expression must keep every alias it refers to and its original binding'
            step(actor, 'undo')
            assert science(actor) == before and history(actor)['title'] == titles[-1], (
                'One Undo removes the whole relation and its aliases without taking the user title'
            )
            step(actor, 'redo')
            assert science(actor) == final, 'One Redo restores the relation and every dependency'
        else:
            assert final == before, 'Refusal of the edit and the fit leaves no playback relations'
        assert history(actor)['title'] == titles[-1], 'Playback preserves the preceding user edit'
        final_file = as_saved(actor, project)
        assert actor.command('save')['reply']['saved'], 'Save the resolved project through the app'
        reopen(actor, project)
        check_reopened_science(actor, final_file)
