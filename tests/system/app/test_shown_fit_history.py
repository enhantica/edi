"""Undo and Redo for a fit the user watches in the native app."""

import json
import re
import shutil
import time

import gemmi
import pytest

from tests.fixtures.assistant_sequence.sequence_rule_projects import write_files
from tests.fixtures.auto_fit_groups.written import project_files
from tests.fixtures.project_save.completion import apply_declared, tree
from tests.fixtures.project_save.reference import declared_rule, saved_triplet
from tests.system.app import test_visible_staged_fit as shown
from tests.system.py import test_e11_t5_dev_native_integration as native

# Leave one slot for the fit under the 20-entry limit in ADR-0149.
LONG_HISTORY = 19
# Close the completed report before the history probe enumerates the window's controls.
HAND_BACK_IDLE = """
    const assistantToggle = named('assistant.toggle');
    function recordIdleAfterPlayback() {
        Qt.callLater(() => {
            if (!watch.log.clicks.length || watch.log.idle || Session.assistant.state !== 'idle'
                    || project.calculating || project.fit.running || project.undoBlocked !== '')
                return;
            if (window.assistantPanelShown && assistantToggle.enabled)
                assistantToggle.clicked();
            if (window.assistantPanelVisible)
                return;
            watch.log.idle = true;
            console.log('Shown hand-back playback is idle');
        });
    }
    Session.assistant.stateChanged.connect(recordIdleAfterPlayback);
    project.calculatingChanged.connect(recordIdleAfterPlayback);
    project.fit.runningChanged.connect(recordIdleAfterPlayback);
    project.undoBlockedChanged.connect(recordIdleAfterPlayback);
    window.assistantPanelVisibleChanged.connect(recordIdleAfterPlayback);
"""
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


def science(actor, *, by_block=False):
    if by_block:
        rows = parameter_rows(actor, saved=False, by_block=True)
        return science_of(actor, rows)
    return native.qml(actor, shown.SCIENCE_SNAPSHOT)


def science_of(actor, rows):
    return {
        'values': {row['path']: row['value'] for row in rows},
        'free': sorted(row['path'] for row in rows if row['free']),
        'relations': native.qml(actor, shown.RELATIONS_SNAPSHOT),
    }


def playback_idle(actor):
    return shown.await_playback(
        actor,
        lambda host: (
            host.command('messages_probe')['ui']['state'] == 'idle'
            and native.qml(host, '!Session.project.calculating && !Session.project.fit.running')
        ),
    )


def parameter_blocks(actor):
    return native.qml(
        actor,
        """(() => {
            const table = Session.project.parameters;
            const starts = [];
            const count = table.count;
            let last = '';
            for (let row = 0; row < count; ++row) {
                const block = table.text(row, 'blockKind') + ':' + table.text(row, 'blockName');
                if (row === 0 || block !== last)
                    starts.push(row);
                last = block;
            }
            starts.push(count);
            return starts;
        })()""",
    )


def parameter_rows(actor, *, saved=True, by_block=False):
    boundaries = parameter_blocks(actor) if by_block else [0, None]
    fields = 'path: item.path, value: item.value, free: item.free'
    if saved:
        fields += ', name: item.fullName, su: item.hasUncertainty ? item.uncertainty : null'
    rows = []
    for start, stop in zip(boundaries[:-1], boundaries[1:], strict=True):
        end = 'table.count' if stop is None else str(stop)
        rows.extend(
            native.qml(
                actor,
                f"""(() => {{
                const table = Session.project.parameters;
                const rows = [];
                for (let row = {start}; row < {end}; ++row) {{
                    const item = table.item(row, 'parameter');
                    rows.push({{{fields}}});
                }}
                return rows;
            }})()""",
            )
        )
    return rows


def project_space_groups(project):
    groups = {}
    for path in (project / 'structures').glob('*.edi'):
        block = gemmi.cif.read(str(path)).sole_block()
        name = gemmi.cif.as_string(block.find_value('_space_group.name_h_m') or '')
        group = gemmi.find_spacegroup_by_name(name)
        assert group is not None, f'{block.name} must declare a recognized space group'
        groups[block.name] = group.xhm()
    return groups


def check_saved_space_groups(project, authored_groups):
    assert project_space_groups(project) == authored_groups, (
        'Save must preserve the authored space group of every structure'
    )


def checked_cell_ties(rows, paths_in_model, authored_groups):
    observed = {row['path']: row for row in rows}
    assert len(rows) == len(paths_in_model) and observed.keys() == paths_in_model, (
        'Read every parameter of the open model exactly once'
    )
    ties = {}
    for structure, group in authored_groups.items():
        assert gemmi.SpaceGroup(group).crystal_system_str() == 'tetragonal', (
            f'The hand-back fixture must author tetragonal symmetry for {structure}'
        )
        a = f'structures[{structure}].cell.length_a'
        b = f'structures[{structure}].cell.length_b'
        assert a in observed and b in observed, f'Read both live cell lengths for {structure}'
        assert observed[b]['value'] == observed[a]['value'], (
            f'Live cell length b must equal a under the authored symmetry of {structure}'
        )
        if observed[a]['free']:
            ties[b] = a
    return ties


def as_saved(actor, project, *, authored_groups=None):
    """The open model with the digits its file keeps.

    A value whose uncertainty the file states ends at that uncertainty's last digit. The file
    states it for a free value and for one a declared relation defines.
    The position of a background point is a setting, not a parameter, and is written exactly.
    Opening calculates what a relation defines from the saved values it names.
    A cell length tied by symmetry to a free length follows its rounded value and uncertainty.
    """
    if authored_groups is not None:
        check_saved_space_groups(project, authored_groups)
        paths_in_model = set(
            native.qml(
                actor,
                """(() => {
                const table = Session.project.parameters;
                return Array.from({length: table.count}, (_, row) => table.text(row, 'path'));
            })()""",
            )
        )
        rows = parameter_rows(actor, by_block=True)
        model = science_of(actor, rows)
    else:
        model = science(actor)
        paths_in_model = model['values'].keys()
        rows = parameter_rows(actor)
    cell_ties = checked_cell_ties(rows, paths_in_model, authored_groups or {})
    aliases = dict(model['relations']['aliases'])
    sides = [text.split('=', 1) for text in model['relations']['enabled']]
    defined = {aliases[left.strip()] for left, _ in sides}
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
    paths = {row['name']: row['path'] for row in rows}
    names = {alias: paths[name] for alias, name in aliases.items()}
    tied = {path: (value, None, False) for path, value in values.items()}
    apply_declared(
        tied, names, {names[left.strip()]: tree(right.strip()) for left, right in sides}
    )
    values = {path: triplet[0] for path, triplet in tied.items()}
    uncertainties = {path: triplet[1] for path, triplet in saved.items()}
    for follower, leader in cell_ties.items():
        values[follower] = values[leader]
        uncertainties[follower] = uncertainties[leader]
    return {**model, 'values': values, 'su': uncertainties}


def ceb6_mode_moments(project):
    """The Ce moments that the magnetic mode amplitudes in the project file give (ADR-0078).

    A mode moves a moment by amplitude x norm x cell length along [-1, 1, 0] of the crystal axes.
    The components beside them in the authored file are rounded to one digit.
    """
    block = gemmi.cif.read(str(project / 'structures/ceb6_55_360.edi')).sole_block()

    def column(tag):
        return [gemmi.cif.as_number(text) for text in block.find_loop(tag)]

    amplitudes = column('_iso_magneticmode_value')
    norms = column('_iso_magneticmodenorm_value')
    length = gemmi.cif.as_number(block.find_value('_cell.length_a'))
    along = {'Ce_1': 0.0, 'Ce_2': 0.0}
    for row, number, factor in zip(
        *(column(f'_iso_magneticmodematrix_{name}') for name in ('row', 'col', 'value')),
        strict=True,
    ):
        mode = int(number) - 1
        along[f'Ce_{int(row)}'] += factor * amplitudes[mode] * norms[mode] * length
    assert all(abs(size - 0.2) < 1e-5 for size in along.values()), (
        'The amplitudes must give the authored moment within its rounding'
    )
    return {
        f'structures[ceb6_55_360].atom_site_moment[{site}].crystalaxis_{axis}': sign * size
        for site, size in along.items()
        for axis, sign in (('x', -1), ('y', 1), ('z', 0))
    }


def check_reopened_science(actor, expected, *, by_block=False):
    if by_block:
        rows = parameter_rows(actor, by_block=True)
        actual = science_of(actor, rows)
    else:
        actual = science(actor)
        rows = parameter_rows(actor)
    assert actual['values'] == pytest.approx(expected['values'], rel=1e-9, abs=1e-12), (
        'The reopened project must retain the saved model at file precision'
    )
    su = {row['path']: row['su'] for row in rows}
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
    assert native.qml(actor, shown.watch_script('history')), (
        'Read the reopened project through its live models'
    )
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
    """Return a project whose run ends before everything is fitted, with its last fit kept.

    Its five datasets start poorly and are fitted each by itself. They need more fits than the 60
    one run makes.
    """
    project = folder / 'five-datasets'
    write_files(project, project_files('five-datasets'))
    return project


def settle_hand_back(actor):
    # Give the full 60-fit sequence time while retaining the ordinary limit between clicks.
    deadline = time.monotonic() + shown.PLAYBACK_SECONDS
    idle = False
    with (actor.folder / 'host.stderr').open('rb') as events:

        def observe(host):
            nonlocal deadline, idle
            lines = events.readlines()
            if any(line.startswith(b'app: click statusBar.fit.button') for line in lines):
                deadline = time.monotonic() + shown.PLAYBACK_SECONDS
            idle = idle or any(
                line.rstrip().endswith(b'Shown hand-back playback is idle') for line in lines
            )
            reply = shown.playback_reply(host)
            if reply and (idle or not reply['value'].get('adopted')):
                return reply
            if time.monotonic() >= deadline:
                raise AssertionError(
                    'The shown hand-back stopped making progress before it settled'
                )
            return None

        return shown.await_playback(actor, observe, seconds=23 * 60)['value']


@pytest.mark.parametrize('modified', [False, True], ids=['clean', 'modified'])
@pytest.mark.parametrize('ending', ['accepted', 'hand-back', 'long'])
def test_kept_shown_fit_is_one_reversible_edit(tmp_path, modified, ending, monkeypatch):
    hand_back = ending == 'hand-back'
    if hand_back:
        # Use the same test pace as the assistant matrix for the 60-fit witness.
        monkeypatch.setenv('EDI_TEST_ASSISTANT_ACTION_PACE', '0.2')
        project, subset = hand_back_project(tmp_path), None
    elif ending == 'long':
        project, subset = shown.mixed_site_project(tmp_path), [*shown.PROFILE, shown.LA_ADP]
    else:
        project, subset = shown.fitted_project(tmp_path), [shown.SCALE, shown.BACKGROUND]
    authored_groups = project_space_groups(project) if hand_back else None
    with shown.shown_fit(tmp_path, project, subset) as actor:
        titles = seed_history(actor, LONG_HISTORY if ending == 'long' else 2, modified=modified)
        observer = shown.watch_script('history', interruption=HAND_BACK_IDLE if hand_back else '')
        assert native.qml(actor, observer), 'Observe the native project through the shown fit'
        before, start = science(actor, by_block=hand_back), history(actor)
        before_file = as_saved(actor, project, authored_groups=authored_groups)
        shown.submit(actor)
        if hand_back:
            outcome = settle_hand_back(actor)
        else:
            outcome = shown.settle(actor)
            playback_idle(actor)
        assert outcome.get('adopted') and shown.fit_report(outcome)['status'] == (
            'handed_back' if hand_back else 'completed'
        ), 'The test must reach the requested ending and keep a real fit'
        if ending == 'long':
            trace = native.qml(actor, shown.LOG)
            assert (
                len(trace['clicks']) > 2 and science(actor)['relations'] != before['relations']
            ), 'The long case must exercise several shown fits and a kept relation'
        fitted, finish = science(actor, by_block=hand_back), history(actor)
        assert fitted != before and finish['modified'], (
            'Adoption must publish changed project contents and mark them modified'
        )
        step(actor, 'undo')
        assert science(actor, by_block=hand_back) == before, (
            'One Undo restores the original values, flags and relations'
        )
        assert history(actor) == {**start, 'redo': True}, (
            'One Undo reconnects to the original revision and its saved or modified mark'
        )
        step(actor, 'redo')
        assert science(actor, by_block=hand_back) == fitted and history(actor) == finish, (
            'One Redo restores the complete adopted fit and marks it modified again'
        )
        fitted_file = as_saved(actor, project, authored_groups=authored_groups)
        assert actor.command('save')['reply']['saved'], 'Save the user edits and the adopted fit'
        if authored_groups is not None:
            check_saved_space_groups(project, authored_groups)
        step(actor, 'undo')
        check_older_steps(actor, titles)
        reopen(actor, project)
        assert history(actor)['title'] == titles[-1], 'The saved title belongs to the user'
        check_reopened_science(actor, fitted_file, by_block=hand_back)
        step(actor, 'undo')
        # The file holds what each value and uncertainty started from, not the earlier Free
        # boxes and relations (ADR-0149), so those stay as they were saved.
        kept = {name: fitted_file[name] for name in ('free', 'relations')}
        check_reopened_science(actor, {**before_file, **kept}, by_block=hand_back)
        assert not history(actor)['undo'], 'Only the last kept fit is reconstructed on open'
        step(actor, 'redo')
        check_reopened_science(actor, fitted_file, by_block=hand_back)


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
        observer = shown.watch_script('history', interruption=interrupt)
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
        watch.log.relationEdit = {original, wanted, live: relations()};
        watch.log.relationEdit.accepted = constraints.setText(row, 'expression', wanted);
    }));
"""


RELATION_REFUSAL = (
    'Auto fit is still running, and until it ends only values, Free flags and settings '
    'can be changed: press Stop, or wait until it has finished, before you make this change'
)


def open_refusal(actor):
    return native.qml(
        actor,
        """(() => {
            const text = testAppObjects.snapshot()
                .find(o => o.objectName === 'refusal.dialog.message' && o.visible);
            return refusal.opened && text ? String(text.text) : '';
        })()""",
    )


def close_refusal(actor):
    """Read the refused edit's dialog, which holds the shown fit while open, and press its OK."""
    seen = shown.await_playback(
        actor, lambda host: open_refusal(host) or shown.playback_reply(host)
    )
    assert seen == RELATION_REFUSAL, 'The refused relation edit must tell the user why'
    assert shown.playback_reply(actor) is None, 'The shown fit waits while the dialog is open'
    delivery = actor.command('dialog_ok', name='refusal.dialog', role='ok')['reply']
    assert delivery['pressed_changes'] > 0, "The user closes the refusal with the dialog's own OK"
    actor.until(lambda _row: not native.qml(actor, 'refusal.visible'))


def test_editing_a_playback_relation_preserves_its_dependencies_and_history(tmp_path):
    project = shown.stage_rule_project(tmp_path, 'ceb6-full')
    subset = [
        'experiment.linked_structures[ceb6].scale',
        'experiment.linked_structures[ceb6_55_360].scale',
    ]
    with shown.shown_fit(tmp_path, project, subset) as actor:
        titles = seed_history(actor, 1, modified=True)
        observer = shown.watch_script('history', interruption=EDIT_NEW_RELATION)
        assert native.qml(actor, observer), (
            'Follow the relation editor on its actual Constraints page'
        )
        before = science(actor)
        shown.submit(actor)
        close_refusal(actor)
        outcome = shown.settle(actor)
        playback_idle(actor)
        edit = native.qml(actor, shown.LOG).get('relationEdit')
        assert edit and edit['original'] in edit['live']['enabled'], (
            'The user must attempt an expression edit on a newly generated, enabled relation'
        )
        assert not edit['accepted'] and outcome.get('adopted'), (
            'The edit is refused while the fit is shown, and the fit then goes on and is kept'
        )
        final = science(actor)
        assert edit['original'] in final['relations']['enabled'], (
            'The kept fit must retain its original tie'
        )
        aliases = dict(final['relations']['aliases'])
        original_aliases = dict(edit['live']['aliases'])
        dependencies = set(re.findall(r'[A-Za-z_]\w*', edit['original'])) & original_aliases.keys()
        assert dependencies and all(
            aliases.get(name) == original_aliases[name] for name in dependencies
        ), 'A surviving expression must keep every alias it refers to and its original binding'
        step(actor, 'undo')
        assert science(actor) == before and history(actor)['title'] == titles[-1], (
            'One Undo removes the whole relation and its aliases without taking the user title'
        )
        step(actor, 'redo')
        assert science(actor) == final, 'One Redo restores the relation and every dependency'
        assert history(actor)['title'] == titles[-1], 'Playback preserves the preceding user edit'
        final_file = as_saved(actor, project)
        final_file['values'] |= ceb6_mode_moments(project)
        # The tie is a plain factor, so opening scales the leader's uncertainty by it too.
        leader, tied = subset
        factor = final_file['values'][tied] / final_file['values'][leader]
        final_file['su'][tied] = factor * final_file['su'][leader]
        assert actor.command('save')['reply']['saved'], 'Save the resolved project through the app'
        reopen(actor, project)
        check_reopened_science(actor, final_file)
