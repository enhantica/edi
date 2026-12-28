"""Follow value edits, Fit and Undo through the original shown Auto fit."""

import json
import shutil
from itertools import pairwise

import pytest

from tests.system.app import test_visible_staged_fit as shown
from tests.system.py import test_e11_t5_dev_native_integration as native

WATCH = r"""
(() => {
    const project = Session.project;
    const table = project.parameters;
    const assistant = Session.assistant;
    const named = name => testAppObjects.snapshot().find(o => o.objectName === name);
    const fit = named('statusBar.fit.button');
    const undo = named('appBar.button.undo');
    if (!fit || !undo)
        return false;

    const watch = Qt.createQmlObject('import QtQml; QtObject { property var log }', fit);
    watch.objectName = 'shownFitValuesObserver';
    watch.log = [];
    function read() {
        const values = {};
        for (let i = 0; i < table.count; ++i) {
            const item = table.item(i, 'parameter');
            values[item.path] = item.value;
        }
        return values;
    }
    const log = (kind, fields = {}) => watch.log.push(Object.assign({kind}, fields));
    const snapshot = (kind, fields = {}) => log(kind, Object.assign({values: read()}, fields));

    let current = read();
    const bound = new WeakSet();
    function changed() {
        const values = read();
        const edits = Object.entries(values).filter(([path, value]) =>
            !Object.is(value, current[path]));
        if (edits.length)
            log('values', {edits});
        current = values;
    }
    function bind() {
        changed();
        for (let i = 0; i < table.count; ++i) {
            const item = table.item(i, 'parameter');
            if (bound.has(item))
                continue;
            bound.add(item);
            item.valueChanged.connect(changed);
        }
    }

    function exposed(control) {
        if (!control || !control.visible || !control.enabled || control.width <= 0
                || control.height <= 0)
            return false;
        for (let parent = control.parent; parent; parent = parent.parent) {
            if (!parent.clip && parent !== window.contentItem)
                continue;
            const p = control.mapToItem(parent, control.width / 2, control.height / 2);
            if (p.x < 0 || p.y < 0 || p.x >= parent.width || p.y >= parent.height)
                return false;
            if (parent === window.contentItem)
                return true;
        }
        return false;
    }
    function hit(control, point) {
        if (!point || !exposed(control))
            return false;
        const p = control.mapFromItem(null, point.x, point.y);
        return p.x >= 0 && p.y >= 0 && p.x < control.width && p.y < control.height;
    }

    const fields = new WeakSet();
    function bindEditor() {
        for (let field = window.activeFocusItem; field; field = field.parent) {
            if (!field.item || !field.item.path || !field.textEdited)
                continue;
            if (fields.has(field))
                return;
            fields.add(field);
            const editor = field;
            editor.textEdited.connect(() => {
                if (!editor.activeFocus || !exposed(editor) || !editor.item || editor.readOnly)
                    return;
                let value = null;
                try { value = Number.fromLocaleString(Qt.locale(), editor.text); } catch (error) {}
                log('typed', {path: editor.item.path, value});

            });
            editor.editingFinished.connect(() => {
                if (editor.item)
                    snapshot('edit-finished', {path: editor.item.path});
            });
            return;
        }
    }

    let point = null;
    let pressed = '';
    assistant.actionPointerMoved.connect(p => { point = p; });
    assistant.actionPointerHidden.connect(() => { point = null; });
    assistant.actionPointerPressed.connect(() => {
        const control = hit(fit, point) ? fit : hit(undo, point) ? undo
            : testAppObjects.snapshot().find(o => o.objectName && hit(o, point));
        pressed = control ? control.objectName : '';
        snapshot('press', {control: pressed});
        bindEditor();
    });
    function clicked(control, kind) {
        snapshot(kind, {pointer: pressed === control.objectName});
        pressed = '';
    }
    fit.clicked.connect(() => clicked(fit, 'fit'));
    undo.clicked.connect(() => clicked(undo, 'undo'));
    project.fit.runningChanged.connect(() => {
        if (project.fit.running) {
            snapshot('fit-start');
        } else {
            // The result's parameter notifications arrive in the same GUI turn as runningChanged.
            Qt.callLater(() => snapshot('fit-result'));
        }
    });
    window.activeFocusItemChanged.connect(bindEditor);
    table.modelReset.connect(bind);
    table.rowsInserted.connect(bind);
    table.dataChanged.connect(changed);
    bind();
    snapshot('before');
    return true;
})()
"""
LOG = 'testAppObjects.snapshot().find(o => o.objectName === "shownFitValuesObserver").log'


def unchecked_project(tmp_path, example):
    project = tmp_path / 'project'
    shutil.copytree(shown.ROOT / 'docs/user/cli' / example / 'project', project)
    for path in project.rglob('*.edi'):
        content = path.read_bytes()
        if b'()' in content:
            path.write_bytes(content.replace(b'()', b''))
    return project


def observe_fit(folder, example, *, show_actions=True):
    with shown.shown_fit(
        folder, unchecked_project(folder, example), None, show_actions=show_actions
    ) as actor:
        before = native.qml(actor, shown.SCIENCE_SNAPSHOT)
        assert before['values'] and before['free'] == [], (
            'The full measured project must begin with every original Free box clear'
        )
        if show_actions:
            assert native.qml(actor, WATCH), (
                'Observe the original value models, editors and physical Fit and Undo buttons'
            )
        shown.submit(actor)
        outcome = shown.settle(actor)
        shown.await_playback(
            actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle'
        )
        actor.until(lambda row: not row['ui']['project']['calculating'])
        final = native.qml(actor, shown.SCIENCE_SNAPSHOT)
        if not show_actions:
            return final, outcome
        count = native.qml(actor, f'{LOG}.length')
        trace = [
            event
            for start in range(0, count, 32)
            for event in native.qml(actor, f'{LOG}.slice({start}, {start + 32})')
        ]
    trace.append({'kind': 'after', 'values': final['values']})
    (folder / 'shown-fit-values.json').write_text(
        json.dumps({'trace': trace, 'outcome': outcome}, indent=2), encoding='utf-8'
    )
    return trace, outcome


def confirmed_undo_presses(trace):
    presses = [i for i, event in enumerate(trace) if event['kind'] == 'press']
    return {
        start
        for start, end in pairwise([*presses, len(trace)])
        if trace[start]['control'] == 'appBar.button.undo'
        and any(event['kind'] == 'undo' and event['pointer'] for event in trace[start:end])
    }


def inspect_steps(trace):
    changes = []
    issues = []
    values = trace[0]['values'].copy()
    checkpoints = [values.copy()]
    drafts = {}
    undo_presses = confirmed_undo_presses(trace)
    fit_number = 0
    undo_seen = False
    undoing = False
    fitting = False
    for index, event in enumerate(trace):
        kind = event['kind']
        unseen = {
            path: value
            for path, value in event.get('values', {}).items()
            if values.get(path) != value
        }
        changes.extend(
            (fit_number, path, values.get(path), value) for path, value in unseen.items()
        )
        values.update(unseen)
        if kind == 'press':
            undoing = index in undo_presses
            fitting = False
            drafts.clear()
        elif kind == 'fit':
            fit_number += 1
            fitting = event['pointer']
            undo_seen = False
            checkpoints.append(values.copy())
        elif kind == 'fit-result':
            if fitting:
                checkpoints.append(values.copy())
            fitting = False
        elif kind == 'undo':
            if undo_seen or values not in checkpoints:
                issues.append(f'Fit {fit_number} did not return to a trial state with one Undo')
            undo_seen = True
            undoing = False
        elif kind == 'typed':
            drafts[event['path']] = event['value']
        elif kind == 'edit-finished':
            drafts.pop(event['path'], None)
        elif kind == 'values':
            if not (fitting or undoing):
                changes.extend(
                    (fit_number, path, values.get(path), value)
                    for path, value in event['edits']
                    if path not in drafts or value != drafts[path]
                )
            values.update(event['edits'])
    return changes, issues


@pytest.mark.parametrize(
    'example',
    ['pd-neut-cwl_lbco-hrpt', 'pd-neut-cwl_cosio-d20'],
    ids=['LBCO-HRPT', 'Co2SiO4'],
)
def test_shown_auto_fit_changes_values_only_through_visible_steps(tmp_path, example, monkeypatch):
    monkeypatch.setenv('EDI_TEST_ASSISTANT_ACTION_PACE', '0.05')
    trace, outcome = observe_fit(tmp_path, example)
    report = shown.fit_report(outcome)
    fits = [event for event in trace if event['kind'] == 'fit']
    undos = [event for event in trace if event['kind'] == 'undo']
    assert len(fits) > 1 and any(
        row['kind'] == 'retry' and row['held'] for row in report['fits']
    ), 'Watch an actual multi-attempt sequence that retries with a held direction'
    assert all(event['pointer'] for event in [*fits, *undos]), (
        'Every Fit and rollback must be a shown click on its real button'
    )
    assert len(report['fits']) == len(fits), 'Every real Fit keeps its corresponding report row'
    changes, undo_issues = inspect_steps(trace)
    assert not changes, (
        f'Every changed value needs its own shown editor, Undo or Fit result; unshown: {changes}'
    )
    assert not undo_issues, f'One visible Undo must restore the trial values: {undo_issues}'

    quiet_folder = tmp_path / 'quiet'
    quiet_folder.mkdir()
    quiet, ordinary = observe_fit(quiet_folder, example, show_actions=False)
    assert trace[-1]['values'] == pytest.approx(quiet['values'], rel=1e-12, abs=1e-12), (
        'Pacing the value edits must preserve the settled scientific result of the same Auto fit'
    )
    reference = shown.fit_report(ordinary)
    fields = ('fits', 'stages', 'held', 'parameters', 'rwp', 'reduced_chi_square')
    assert all(report[field] == reference[field] for field in fields), (
        'Showing and editing values must preserve the fit outcomes and report rows'
    )
