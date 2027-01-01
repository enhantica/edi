"""Follow value edits, Fit and Undo through the original shown Auto fit."""

import json
import os
import re
import shutil
import subprocess
import sys
from collections import defaultdict
from decimal import Decimal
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
    if (!fit || !undo || !testAppObjects.beginSolverTrace())
        return false;
    WATCH_FREE_CLICKS

    const watch = Qt.createQmlObject('import QtQml; QtObject { property var log }', fit);
    watch.objectName = 'shownFitValuesObserver';
    watch.log = [];
    const read = () => testAppObjects.fitValues();
    function freePaths() {
        const free = new Set();
        for (let i = 0; i < table.count; ++i) {
            const item = table.item(i, 'parameter');
            if (item && item.free)
                free.add(item.path);
        }
        return Array.from(free).sort();
    }
    const log = (kind, fields = {}) => watch.log.push(Object.assign({kind}, fields));
    function snapshot(kind, details = {}) {
        const values = read();
        const fields = details.fields ?? openedFields();
        log(kind, Object.assign({values, fields, free: freePaths()}, details));
    }

    let current = read();
    // Keep Qt's JavaScript wrappers alive through model changes and use identity comparisons.
    const bound = [];
    function changed() {
        const values = read();
        const edits = Object.entries(values).filter(([path, value]) =>
            !Object.is(value, current[path]));
        const lost = Object.keys(current).some(path =>
            !Object.prototype.hasOwnProperty.call(values, path));
        if (edits.length || lost)
            log('values', {edits, values, fields: openedFields()});
        current = values;
    }
    function bind() {
        changed();
        for (let i = 0; i < table.count; ++i) {
            const item = table.item(i, 'parameter');
            if (!item || bound.indexOf(item) !== -1)
                continue;
            bound.push(item);
            item.valueChanged.connect(changed);
            item.freeChanged.connect(() => snapshot('free'));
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

    function popupUncovered(editor) {
        // The parameter menu lives on the window overlay, outside the table.
        let popup = editor;
        while (popup && popup.objectName !== 'Menu') {
            if (popup.opacity === 0)
                return false;
            popup = popup.parent;
        }
        if (!popup || !popup.parent || !testAppObjects.itemCenterExposed(editor))
            return false;
        const center = editor.mapToItem(popup.parent, editor.width / 2, editor.height / 2);
        return popup.opacity > 0 && popup.parent.childAt(center.x, center.y) === popup;
    }

    const observedEditors = [];
    function openedFields() {
        const fields = [];
        for (const editor of testAppObjects.snapshot()) {
            if (!/^parameters\.value\.\d+\.popup\.value$/.test(editor.objectName)
                    || !editor.item || editor.readOnly || !popupUncovered(editor))
                continue;
            let editorId = observedEditors.indexOf(editor);
            if (editorId < 0) {
                editorId = observedEditors.length;
                observedEditors.push(editor);
                const record = () => snapshot('field', {fields: openedFields()});
                editor.textChanged.connect(record);
                editor.visibleChanged.connect(record);
            }
            let number = null;
            try { number = Number.fromLocaleString(Qt.locale(), editor.text); } catch (error) {}
            fields.push({editor: editorId, path: editor.item.path, number});
        }
        return fields;
    }

    let point = null;
    let pressed = '';
    let lastFields = '';
    assistant.actionPointerMoved.connect(p => {
        point = p;
        const fields = openedFields();
        const key = JSON.stringify(fields);
        if (key !== lastFields)
            snapshot('field', {fields});
        lastFields = key;
    });
    assistant.actionPointerHidden.connect(() => { point = null; });
    watchFreeClicks(assistant, hit, event => snapshot('free-click', event));
    assistant.actionPointerPressed.connect(() => {
        const control = hit(fit, point) ? fit : hit(undo, point) ? undo
            : testAppObjects.snapshot().find(o => o.objectName && hit(o, point));
        pressed = control ? control.objectName : '';
        snapshot('press', {control: pressed,
            solverCount: testAppObjects.solverCalls().length,
            input: pressed === fit.objectName || pressed === undo.objectName
                ? testAppObjects.pendingFit() : {}});

    });
    function clicked(control, kind) {
        snapshot(kind, {pointer: pressed === control.objectName});
        pressed = '';
    }
    fit.clicked.connect(() => clicked(fit, 'fit'));
    undo.clicked.connect(() => clicked(undo, 'undo'));
    project.fit.runningChanged.connect(() => {
        snapshot(project.fit.running ? 'fit-start' : 'fit-publishing',
            {input: testAppObjects.pendingFit()});
    });
    project.fit.stepTextChanged.connect(() => {
        if (!project.fit.running && project.fit.stagedText
                && project.fit.stepText !== project.fit.stagedText)
            snapshot('fit-result', {caption: project.fit.stepText,
                solverCount: testAppObjects.solverCalls().length});
    });
    project.fit.finished.connect(() => snapshot('fit-finished'));
    project.recalculated.connect(() => snapshot('calculated'));
    table.modelReset.connect(bind);
    table.rowsInserted.connect(bind);
    table.rowsRemoved.connect(changed);
    table.dataChanged.connect(changed);
    bind();
    snapshot('before');
    return true;
})()
""".replace('WATCH_FREE_CLICKS', shown.FREE_CLICK_WATCH)
LOG = 'testAppObjects.snapshot().find(o => o.objectName === "shownFitValuesObserver").log'


def unchecked_project(tmp_path, example):
    project = tmp_path / 'project'
    shutil.copytree(shown.ROOT / 'tests/fixtures/projects' / example / 'project', project)
    for path in project.rglob('*.edi'):
        content = path.read_bytes()
        if b'()' in content:
            path.write_bytes(content.replace(b'()', b''))
    return project


@pytest.fixture(scope='module')
def expected_app_source():
    source = os.environ.get('EDI_EXPECTED_APP_SOURCE')
    if source is None:
        source = subprocess.check_output(
            ['git', 'rev-parse', 'HEAD'], cwd=shown.ROOT, text=True
        ).strip()
    assert re.fullmatch(r'[0-9a-f]{40}', source), (
        'Use the full clean commit in EDI_EXPECTED_APP_SOURCE for an app from another checkout'
    )
    return source


def verify_app_source(actor, expected):
    source = native.qml(
        actor, 'testAppObjects.buildRevision ? testAppObjects.buildRevision() : null'
    )
    assert source == expected, (
        'The running app must carry the requested clean source stamp. '
        f'Expected {expected}; observed {source!r}'
    )


def read_trace(actor):
    count = native.qml(actor, f'{LOG}.length')
    return [
        event
        for start in range(0, count, 32)
        for event in native.qml(actor, f'{LOG}.slice({start}, {start + 32})')
    ]


def observe_editor_control(folder, expected_source):
    path = 'experiment.instrument_profile.broad_lorentz_y'
    requested = 0.03125
    call_id = 'visible-single-edit'
    call = native.tool_call('set_parameters', call_id, values=[{'path': path, 'value': requested}])
    project = unchecked_project(folder, 'pd-neut-cwl_lbco-hrpt')
    with shown.shown_fit(folder, project, None) as actor:
        verify_app_source(actor, expected_source)
        actor.configure_turns([[call]])
        assert native.qml(actor, WATCH), 'Observe the same original popup editor used by Auto fit'
        actor.until(lambda _row: native.qml(actor, 'Session.assistant.draftAdmissionReady'))
        assert native.qml(actor, 'Session.assistant.submitDraft("Set Lorentz-Y to 0.03125.")'), (
            'Send one ordinary shown assistant request that changes a real parameter'
        )
        reply = shown.await_playback(
            actor,
            lambda host: (
                shown.replies(host).get(call_id)
                if host.trace.with_suffix('.sent.jsonl').exists()
                else None
            ),
        )
        shown.await_playback(
            actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle'
        )
        trace = read_trace(actor)
    (folder / 'editable-field.json').write_text(
        json.dumps({'source': expected_source, 'trace': trace, 'reply': reply}, indent=2),
        encoding='utf-8',
    )
    first_write = next(
        (i for i, row in enumerate(trace) if row['values'][path] == requested), None
    )
    assert reply['success'] and first_write and trace[-1]['values'][path] == requested, (
        'The ordinary shown control must change the original Lorentz-Y value once it is sent'
    )
    before = next((row['fields'] for row in reversed(trace[:first_write]) if 'fields' in row), [])
    assert shown_editor_write(trace, first_write, len(trace), path, before), (
        'The ordinary control must expose the field before the model write and show its new number'
    )


@pytest.fixture(scope='module')
def checked_editor_observer(tmp_path_factory, expected_app_source):
    with pytest.MonkeyPatch.context() as environment:
        environment.setenv('EDI_TEST_ASSISTANT_ACTION_PACE', '0.05')
        observe_editor_control(
            tmp_path_factory.mktemp('shown-value-editor-control'), expected_app_source
        )
        yield expected_app_source


def observe_fit(folder, example, expected_source, *, show_actions=True):
    project = unchecked_project(folder, example)
    return observe_project_fit(
        folder, project, None, expected_source, initially_ticked=False, show_actions=show_actions
    )


def observe_project_fit(
    folder, project, subset, expected_source, *, initially_ticked, show_actions=True, watch=WATCH
):
    with shown.shown_fit(folder, project, subset, show_actions=show_actions) as actor:
        verify_app_source(actor, expected_source)
        before = native.qml(actor, shown.SCIENCE_SNAPSHOT)
        assert before['values'] and bool(before['free']) is initially_ticked, (
            'The desktop project must open with the authored Free-box selection'
        )
        if show_actions:
            assert native.qml(actor, watch), (
                'Observe the original value models, editors and physical Fit and Undo buttons'
            )
        shown.submit(actor)
        outcome = shown.settle(actor)
        shown.await_playback(
            actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle'
        )
        actor.until(lambda row: not row['ui']['project']['calculating'])
        final = native.qml(actor, 'testAppObjects.fitValues()')
        if not show_actions:
            return final, outcome
        calls = native.qml(actor, 'testAppObjects.solverCalls()')
        trace = read_trace(actor)
        free = native.qml(actor, shown.SCIENCE_SNAPSHOT)['free']
    trace.append({'kind': 'after', 'values': final, 'free': free})
    (folder / 'shown-fit-values.json').write_text(
        json.dumps(
            {
                'source': expected_source,
                'trace': trace,
                'solvers': calls,
                'outcome': outcome,
            },
            indent=2,
        ),
        encoding='utf-8',
    )
    return trace, calls, outcome


FIT = 'statusBar.fit.button'
UNDO = 'appBar.button.undo'
TIED = (
    ('structure.cell.length_a', 'structure.cell.length_b', 'structure.cell.length_c'),
    ('structure.atom_sites[La].adp_iso', 'structure.atom_sites[Ba].adp_iso'),
    ('structure.atom_sites[Co1].adp_iso', 'structure.atom_sites[Co2].adp_iso'),
)


def changed(before, after):
    return {path for path in before.keys() | after.keys() if before.get(path) != after.get(path)}


def transitions(trace):
    return {
        index: changed(before['values'], after['values'])
        for index, (before, after) in enumerate(pairwise(trace), 1)
    }


def solver_input_values(press, ordinal, caption):
    live = press['values']
    pending = press['input']
    axes = {9: (1, 0, 0), 10: (0, 1, 0), 11: (0, 0, 1)}
    if (
        ordinal not in axes
        or pending['stage'] != 'effect.preferred_orientation'
        or pending['kind'] != 'first'
        or caption != f'Step {ordinal - 2}: Preferred orientations r · rejected'
    ):
        return live
    # Co2SiO4 tries the three neutral axial corrections in candidates absent from
    # its live project. Every existing value still has to come from the screen.
    index_h, index_k, index_l = axes[ordinal]
    root = 'experiment.preferred_orientation[cosio]'
    candidate = {
        f'{root}.index_h': index_h,
        f'{root}.index_k': index_k,
        f'{root}.index_l': index_l,
        f'{root}.march_r': 1,
        f'{root}.march_random_fract': 0,
    }
    if candidate.keys() & live.keys() or candidate.keys() & set(pending['free']) != {
        f'{root}.march_r'
    }:
        return live
    return live | candidate


def check_solver(start, expected, free, calls, issues):
    if not calls:
        issues.append(f'Fit press at observation {start} reached no solver')
    if sum(call['iterations'] > 0 for call in calls) > 1:
        issues.append(f'Fit at {start} started extra solver work without its own click')
    for call in calls:
        provider = call['provider']
        moved = changed(expected, call['values'])
        wrong_start = {
            path
            for path, number in provider.items()
            if path not in expected or number != expected[path]
        }
        if moved or wrong_start or set(provider) != free:
            issues.append(
                f'Fit at {start} solver inputs differ: values {sorted(moved | wrong_start)}, '
                f'Free {sorted(set(provider) ^ free)}'
            )


def fit_writes(trace, solvers, writes, issues):
    allowed = set()
    consumed = set()
    presses = [i for i, row in enumerate(trace) if row.get('control') == FIT]
    for ordinal, (start, stop) in enumerate(pairwise([*presses, len(trace)]), 1):
        press = trace[start]
        boundaries = trace[start:stop]
        clicks = [row for row in boundaries if row['kind'] == 'fit']
        begins = [row for row in boundaries if row['kind'] == 'fit-start']
        publication = next(
            (i for i in range(start, stop) if trace[i]['kind'] == 'fit-publishing'), None
        )
        result = next((i for i in range(start, stop) if trace[i]['kind'] == 'fit-result'), None)
        if not (press['input'] and len(clicks) == 1 and begins and publication and result):
            issues.append(f'Fit press at observation {start} lacks its actual start and result')
            continue
        expected = solver_input_values(press, ordinal, trace[result]['caption'])
        if not clicks[0]['pointer'] or (
            press['values'] != begins[0]['values'] or expected != press['input']['values']
        ):
            issues.append(f'Fit at observation {start} differs from its actual input project')
        first_solver = press['solverCount']
        last_solver = trace[result]['solverCount']
        consumed.update(range(first_solver, last_solver))
        calls = solvers[first_solver:last_solver]
        free = set(press['input']['free'])
        check_solver(start, expected, free, calls, issues)
        if calls:
            allowed.update(result_writes(trace, writes, publication, stop, free, calls[-1]))
    for index, solver in enumerate(solvers):
        if index not in consumed and solver['iterations'] > 0:
            issues.append(f'Solver call {index} took iterations outside a shown Fit')
    return allowed


def result_writes(trace, writes, publication, stop, free, call):
    expected = call['result']
    fitted = free.copy()
    for group in TIED:
        for path in free.intersection(group):
            fitted.update(
                peer for peer in group if peer in expected and expected[peer] == expected[path]
            )
    allowed = set()
    for i in range(publication, stop):
        for path in writes[i] & fitted:
            if path in expected and trace[i]['values'].get(path) == expected[path]:
                allowed.add((i, path))
                fitted.remove(path)
    return allowed


def shown_editor_write(trace, write, stop, path, before):
    opened = {field['editor'] for field in before if field['path'] == path}
    number = trace[write]['values'].get(path)
    if not opened or number is None or 'fields' not in trace[write]:
        return False
    for row in trace[write:stop]:
        if row['values'].get(path) != number:
            return False
        if 'fields' not in row:
            continue
        fields = [
            field for field in row['fields'] if field['path'] == path and field['editor'] in opened
        ]
        opened.intersection_update(field['editor'] for field in fields)
        if not opened:
            return False
        if any(field['number'] == number for field in fields):
            return True
    return False


def shown_step_writes(trace, write, stop, paths, before):
    shown = {path for path in paths if shown_editor_write(trace, write, stop, path, before)}
    if not shown or shown == paths:
        return shown

    # The first editor admits the grouped write. The later editors must show
    # those same values before the next Fit, without writing them again.
    values = trace[write]['values']
    pending = paths - shown
    for row in trace[write:stop]:
        pending = {path for path in pending if row['values'].get(path) == values.get(path)}
        for field in row.get('fields', []):
            path = field['path']
            if (
                path in pending
                and field['number'] is not None
                and field['number'] == values.get(path)
            ):
                shown.add(path)
                pending.remove(path)
        if not pending:
            break
    return shown


def editor_writes(trace, writes):
    allowed = set()
    presses = [i for i, row in enumerate(trace) if row.get('control') == FIT]
    for start, end in pairwise([0, *presses]):
        pending = set(trace[end]['input'].get('held', []))
        before = []
        for index in range(start + 1, end):
            row = trace[index]
            if row.get('control') == UNDO:
                before = []
                continue
            shown = shown_step_writes(trace, index, end, pending & writes[index], before)
            allowed.update((index, path) for path in shown)
            pending -= shown
            before = row.get('fields', before)
    return allowed


UNTICKED_UNDOS = {
    'pd-neut-cwl_lbco-hrpt': {},
    'pd-neut-cwl_cosio-d20': {9: 8, 10: 8, 11: 8, 14: 0, 16: 12},
}


def fit_publication(trace, solvers, start, stop):
    result = next((i for i in range(start, stop) if trace[i]['kind'] == 'fit-result'), None)
    if result is None:
        return None
    count = trace[result]['solverCount']
    if count <= trace[start]['solverCount']:
        return None
    expected = solvers[count - 1]['result']
    for observed in trace[result:stop]:
        if observed['kind'] == 'press':
            break
        if observed['values'] == expected:
            return expected
    return None


def undo_free_issues(trace):
    issues = []
    for i, press in enumerate(trace):
        if press.get('control') != UNDO:
            continue
        for row in trace[i + 1 :]:
            if row['kind'] == 'press':
                break
            if row['kind'] == 'undo' and row['pointer']:
                before, after = set(press['free']), set(row['free'])
                if before != after:
                    issues.append(
                        f'Undo at {i} changed Free: cleared {sorted(before - after)}, '
                        f'checked {sorted(after - before)}'
                    )
                break
    return issues


def undo_writes(trace, solvers, writes, editors, reference, plan, issues):
    allowed = set()
    ordinals = set()
    presses = [i for i, row in enumerate(trace) if row.get('control') == FIT]
    for ordinal, (press, stop) in enumerate(pairwise([*presses, len(trace)]), 1):
        undos = [i for i in range(press + 1, stop) if trace[i].get('control') == UNDO]
        if len(undos) != int(ordinal in plan):
            issues.append(f'Fit {ordinal} expected {int(ordinal in plan)} Undo, saw {len(undos)}')
            continue
        if not undos:
            continue
        ordinals.add(ordinal)
        start = undos[0]
        destination = plan[ordinal]
        target = (
            fit_publication(trace, solvers, presses[destination - 1], presses[destination])
            if destination
            else trace[0]['values']
        )
        if target is None:
            issues.append(f'Undo after Fit {ordinal} has no Fit {destination} publication')
            continue
        expected_fit = target.copy()
        for i, path in sorted(editors):
            if start < i < stop:
                expected_fit[path] = trace[i]['values'][path]
        if expected_fit != (trace[stop]['values'] if stop < len(trace) else reference):
            issues.append(f'Undo after Fit {ordinal} did not lead from checkpoint {destination}')
        before = trace[start]['values']
        clicks = [row for row in trace[start:stop] if row['kind'] == 'undo' and row['pointer']]
        arrived = next((i for i in range(start + 1, stop) if trace[i]['values'] == target), None)
        if len(clicks) != 1 or arrived is None or before == target:
            issues.append(
                f'Undo after Fit {ordinal} did not restore checkpoint {destination} once'
            )
            continue
        restored = set()
        for i in range(start + 1, arrived + 1):
            for path in writes[i] - restored:
                if path in target and trace[i]['values'].get(path) == target[path]:
                    allowed.add((i, path))
                    restored.add(path)
    if ordinals != plan.keys():
        issues.append(
            f'Expected the authored Undo ordinals {sorted(plan)}, saw {sorted(ordinals)}'
        )
    return allowed


def inspect_steps(trace, solvers, final_values, plan):
    issues = undo_free_issues(trace)
    writes = transitions(trace)
    editors = editor_writes(trace, writes)
    allowed = fit_writes(trace, solvers, writes, issues) | editors
    allowed |= undo_writes(trace, solvers, writes, editors, final_values, plan, issues)
    unexpected = [
        (i, path, trace[i - 1]['values'].get(path), trace[i]['values'].get(path))
        for i, paths in writes.items()
        for path in sorted(paths)
        if (i, path) not in allowed
    ]
    return unexpected, issues


def report_rows(report):
    columns = {
        'fits': ('scope', 'stage', 'stage_index', 'kind', 'held', 'reason'),
        'stages': ('scope', 'name', 'status', 'reason', 'tried', 'accepted'),
        'held': ('path', 'rule', 'value'),
        'moments': ('scope', 'path', 'stage'),
        'banks': ('name',),
    }
    rows = {
        name: [tuple(row[key] for key in keys) for row in report[name]]
        for name, keys in columns.items()
    }
    if (trial := report['trial']) is not None:
        rows['trial'] = (trial['stage'], trial['scope'], [bank['name'] for bank in trial['banks']])
    return rows


def assert_report_parameters(report, reference):
    shown_rows, quiet_rows = (source['parameters'] for source in (report, reference))
    number_keys = ('start', 'value', 'su')
    assert report['scope'] == reference['scope'], (
        'The shown report must preserve the fitted datasets'
    )
    assert len(shown_rows) == len(quiet_rows) and shown_rows, (
        'The shown report must include every fitted parameter from the quiet report'
    )
    for shown_row, quiet_row in zip(shown_rows, quiet_rows, strict=True):
        assert shown_row.keys() == quiet_row.keys() and all(
            shown_row[key] == quiet_row[key] for key in quiet_row.keys() - set(number_keys)
        ), f'The shown parameter row must preserve its identity, unit and dataset: {quiet_row}'
        for key in number_keys:
            expected = quiet_row[key]
            assert shown_row[key] == (
                None if expected is None else pytest.approx(expected, rel=1e-10, abs=1e-12)
            ), f'The shown parameter {quiet_row["path"]} must preserve its reported {key}'


def repeated_retry_steps(trace, presses):
    issues = []
    writes = transitions(trace)
    for ordinal, (start, stop) in enumerate(pairwise([-1, *presses, len(trace)])):
        undos = []
        held = {
            path
            for row in trace[start + 1 : stop + 1]
            for path in (row.get('input') or {}).get('held', [])
        }
        openings = defaultdict(list)
        edits = defaultdict(list)
        before = []
        for i in range(start + 1, stop):
            row = trace[i]
            if row['kind'] == 'undo':
                undos.append(i)
            if row.get('control') == UNDO:
                before = []
                continue
            for path in shown_step_writes(trace, i, stop, held & writes.get(i, set()), before):
                edits[path].append((i, trace[i - 1]['values'].get(path), row['values'][path]))
            if 'fields' in row:
                previous = {(field['path'], field['editor']) for field in before}
                for field in row['fields']:
                    path = field['path']
                    if path in held and (path, field['editor']) not in previous:
                        openings[path].append(i)
                before = row['fields']
        if undos and ordinal == 0:
            issues.append(f'Undo clicks before the first Fit at {undos}')
        elif len(undos) > 1:
            issues.append(f'After Fit {ordinal}: repeated Undo clicks at {undos}')
        issues.extend(
            f'After Fit {ordinal}: repeated shown steps for {path}, '
            f'field openings {openings[path]}, writes {edits[path]}'
            for path in sorted(openings.keys() | edits.keys())
            if len(openings[path]) > 1 or len(edits[path]) > 1
        )
    return issues


def assert_first_held_continuation(trace, solvers, start, stop, held):
    result = next((i for i in range(start, stop) if trace[i]['kind'] == 'fit-result'), None)
    assert result is not None and trace[result]['caption'].endswith(' · continues'), (
        'The first selected trial must report a continuation before its held retry'
    )
    calls = solvers[trace[start]['solverCount'] : trace[result]['solverCount']]
    assert calls, 'The continuing first trial must have run a real solver'
    trial = calls[-1]['result']
    published = next((i for i in range(result, stop) if trace[i]['values'] == trial), None)
    assert published is not None, 'The desktop must publish the complete continuing trial'
    gap = trace[published : stop + 1]
    unexpected = [
        (path, trial.get(path), row['values'].get(path))
        for row in gap
        for path in sorted(changed(trial, row['values']) - {held})
    ]
    assert not unexpected and not any(row['kind'] == 'undo' for row in trace[start:stop]), (
        f'The continuation keeps every other fitted value without an Undo. {unexpected[:8]}'
    )
    free = set(trace[start]['free'])
    observed_free = [set(row['free']) for row in gap if 'free' in row]
    assert set(trace[stop]['free']) == free - {held} and all(
        seen <= before and free - {held} <= seen
        for before, seen in pairwise([free, *observed_free])
    ), 'Only the held Free box may clear between the continuing trial and its retry'
    clicks = [row for row in gap if row['kind'] == 'free-click']
    assert len(clicks) == 1 and shown.held_box_click(clicks[0], held), (
        'The continuation must click the original held Free box and turn it off'
    )
    assert any(
        start < i < stop and path == held for i, path in editor_writes(trace, transitions(trace))
    ), 'The continuation sets the held value in its original field before the retry'


def assert_selected_second_attempt(trace, solvers, presses):
    assert len(presses) >= 4, 'The selected Co2SiO4 run must reach its authored second attempt'
    opening = trace[0]['values']
    scale, second = presses[2:4]
    clicks = [row for row in trace[presses[1] : scale] if row['kind'] == 'undo' and row['pointer']]
    assert len(clicks) == 1 and clicks[0]['values'] == opening, (
        'Undo of the first attempt must visibly restore the opening project before the scale Fit'
    )
    assert (
        trace[scale]['values'] == opening and trace[scale]['input']['stage'] == 'structure.scale'
    ), 'The scale Fit must take its starting values from the exact restored opening project'
    result = fit_publication(trace, solvers, scale, second)
    assert result and changed(opening, result) == {'experiment.linked_structures[cosio].scale'}, (
        'Only the actual scale Fit can change a number before the second attempt'
    )
    assert trace[second]['values'] == result, (
        'The second attempt must start from the restored opening values plus the published scale'
    )
    end = presses[4] if len(presses) > 4 else len(trace)
    settled = next((row for row in trace[second:end] if row['kind'] == 'fit-result'), None)
    assert settled and ', second attempt · ' in settled['caption'], (
        'The fourth Fit must be the named second attempt of the selected Co2SiO4 fit'
    )
    press = trace[second]
    calls = solvers[press['solverCount'] : settled['solverCount']]
    issues = []
    check_solver(second, result, set(press['input']['free']), calls, issues)
    assert not issues, (
        f'The second solver must use the restored opening values and scale: {issues}'
    )


TABLE_ROWS = r"""
    function tableRows() {
        return testAppObjects.snapshot()
            .filter(cell => /^parameters\.value\.\d+$/.test(cell.objectName)
                && cell.item && paths.includes(cell.item.path) && exposed(cell)
                && !cell.activeFocus && cell.contentWidth <= cell.width)
            .map(cell => ({path: cell.item.path, value: cell.item.value, text: cell.text}));
    }
"""

RADIUS = 'experiment.extinction.domain_radius'
OFFSET = 'experiment.instrument.calib_twotheta_offset'
TABLE_PATHS = {
    'sc-neut-cwl_tb2ti2o7-heidi': [RADIUS],
    'pd-neut-cwl_cosio-d20_2k': [OFFSET],
}


def table_watch(paths):
    return WATCH.replace(
        '    function snapshot(kind, details = {}) {',
        f'    const paths = {json.dumps(paths)};\n'
        + TABLE_ROWS
        + '    function snapshot(kind, details = {}) {',
    ).replace(
        'Object.assign({values, fields, free: freePaths()}, details)',
        'Object.assign({values, fields, free: freePaths(), table: tableRows()}, details)',
    )


def assert_table_values(trace, start, stop, path, expected, boundary):
    cells = [
        cell
        for event in trace[start:stop]
        if event['values'].get(path) == expected
        for cell in event.get('table', [])
        if cell['path'] == path
    ]
    assert cells, f'The shown Analysis table must expose {path} at {boundary}'
    for cell in cells:
        # These fixture cells show decimal numbers, rounded at the displayed digit.
        text = cell['text'].strip().rstrip('°').strip().replace('\N{MINUS SIGN}', '-')
        assert re.fullmatch(r'[-+]?\d+(?:\.\d+)?', text), (
            f'The shown Analysis cell for {path} at {boundary} must contain a decimal value'
        )
        shown_value = Decimal(text)
        half_digit = Decimal(5).scaleb(shown_value.as_tuple().exponent - 1)
        assert (
            cell['value'] == expected and abs(shown_value - Decimal(str(expected))) <= half_digit
        ), (
            f'The shown Analysis cell for {path} at {boundary} must show the current project '
            f'value {expected}, observed row {cell["value"]} and text {cell["text"]!r}'
        )


def assert_shown_table_follows_hold_undo_and_second_attempt(trace, solvers, presses, paths):
    undos = [i for i, row in enumerate(trace) if row['kind'] == 'undo' and row['pointer']]
    if RADIUS in paths:
        assert len(presses) == 7 and len(undos) == 4, (
            'The selected HEiDi run must reach both held continuations and their real Undo clicks'
        )
        for trial, rollback in ((1, undos[0]), (5, undos[2])):
            before_hold, held_fit, next_fit = presses[trial - 1 : trial + 2]
            result = next(
                row for row in trace[before_hold:held_fit] if row['kind'] == 'fit-result'
            )
            published = solvers[result['solverCount'] - 1]['result'][RADIUS]
            assert_table_values(trace, before_hold, held_fit + 1, RADIUS, 0, 'the shown hold')
            assert_table_values(trace, rollback, next_fit, RADIUS, published, 'the restored trial')
            assert_table_values(
                trace,
                rollback,
                next_fit + 1,
                RADIUS,
                trace[0]['values'][RADIUS],
                'the shown reset',
            )
        scale, second, retry = presses[3:6]
        result = next(row for row in trace[second:retry] if row['kind'] == 'fit-result')
        assert ', second attempt · ' in result['caption'], (
            'The fifth HEiDi Fit must be the shown second attempt'
        )
        assert_table_values(
            trace, scale, second + 1, RADIUS, trace[0]['values'][RADIUS], 'the second attempt'
        )
    else:
        assert len(presses) == 6 and len(undos) == 3, (
            'The selected Co2SiO4 run must reach the second attempt and its real Undo click'
        )
        scale, second = presses[2:4]
        # Instrument is visible before the second attempt. The scale row stays out of view.
        # assert_selected_second_attempt checks its publication and solver input.
        assert_table_values(
            trace,
            scale,
            second + 1,
            OFFSET,
            trace[0]['values'][OFFSET],
            'the opening offset before the second attempt',
        )


@pytest.mark.skipif(sys.platform != 'linux', reason='Solver observation uses Linux linking')
@pytest.mark.parametrize(
    ('example', 'held'),
    [
        pytest.param(None, shown.PROFILE[1], id='LBCO-HRPT-mixed-site'),
        pytest.param('pd-neut-cwl_cosio-d20_2k', shown.PROFILE[1], id='Co2SiO4-2K-ticked'),
        pytest.param(
            'sc-neut-cwl_tb2ti2o7-heidi',
            'experiment.extinction.domain_radius',
            id='Tb2Ti2O7-HEiDi-ticked',
        ),
    ],
)
def test_held_retry_reaches_fit_without_repeating_shown_steps(
    tmp_path, example, held, checked_editor_observer
):
    if example is None:
        project = shown.mixed_site_project(tmp_path)
        subset = [*shown.PROFILE, shown.LA_ADP]
    else:
        project = tmp_path / 'project'
        shutil.copytree(shown.CASES / example / 'project', project)
        subset = None
    trace, solvers, outcome = observe_project_fit(
        tmp_path,
        project,
        subset,
        checked_editor_observer,
        initially_ticked=example is not None,
        watch=table_watch(TABLE_PATHS[example]) if example in TABLE_PATHS else WATCH,
    )
    presses = [i for i, row in enumerate(trace) if row.get('control') == FIT]
    issues = repeated_retry_steps(trace, presses)
    assert not issues, (
        f'Each Fit can have one following Undo and one step per held value. {issues}'
    )
    fits = shown.fit_report(outcome).get('fits', [])
    assert len(presses) == len(fits) and len(presses) >= 2, (
        f'The original selected trial and its held retry must both reach a visible Fit and '
        f'appear in the report. Observed {len(presses)} Fit presses. {outcome.get("message", "")}'
    )
    actual = [row for row in trace if row['kind'] in {'fit', 'undo'}]
    assert sum(row['kind'] == 'fit' for row in actual) == len(presses) and all(
        row['pointer'] for row in actual
    ), 'Every recorded Fit and Undo must be delivered to its original button'
    issues = undo_free_issues(trace)
    assert not issues, f'Every audited Undo must preserve the Free set: {issues}'
    first, second = (trace[i] for i in presses[:2])
    assert (
        held in first['input']['free']
        and held in second['input']['held']
        and set(second['input']['held']) == set(fits[1]['held'])
    ), f'The second visible Fit must hold the originally free {held}'
    assert_first_held_continuation(trace, solvers, presses[0], presses[1], held)
    if example == 'pd-neut-cwl_cosio-d20_2k':
        assert_selected_second_attempt(trace, solvers, presses)
    if example in TABLE_PATHS:
        assert_shown_table_follows_hold_undo_and_second_attempt(
            trace, solvers, presses, TABLE_PATHS[example]
        )
    boundaries = trace[presses[1] : presses[2] if len(presses) > 2 else None]
    clicks = [row for row in boundaries if row['kind'] == 'fit' and row['pointer']]
    result = next((row for row in boundaries if row['kind'] == 'fit-result'), None)
    assert len(clicks) == 1 and result is not None, (
        'The held retry must deliver one real Fit click and publish its result'
    )
    calls = solvers[second['solverCount'] : result['solverCount']]
    assert calls and all(
        call['values'].get(held) == second['values'].get(held) == 0
        and held not in call['provider']
        for call in calls
    ), (
        f'The retry solver must start with {held} held at the displayed zero. '
        f'Screen {second["values"].get(held)}, solver '
        f'{[(call["values"].get(held), call["provider"].get(held)) for call in calls]}'
    )


@pytest.mark.skipif(sys.platform != 'linux', reason='Solver observation uses Linux linking')
@pytest.mark.parametrize(
    'example',
    ['pd-neut-cwl_lbco-hrpt', 'pd-neut-cwl_cosio-d20'],
    ids=['LBCO-HRPT', 'Co2SiO4'],
)
def test_shown_auto_fit_changes_values_only_through_visible_steps(
    tmp_path, example, checked_editor_observer
):
    trace, solvers, outcome = observe_fit(tmp_path, example, checked_editor_observer)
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
    quiet_folder = tmp_path / 'quiet'
    quiet_folder.mkdir()
    quiet, ordinary = observe_fit(
        quiet_folder, example, checked_editor_observer, show_actions=False
    )
    changes, issues = inspect_steps(trace, solvers, quiet, UNTICKED_UNDOS[example])
    assert not changes and not issues, (
        f'Every value needs a real edit, the restored trial, or its own Fit result; '
        f'unshown: {changes[:12]}; invalid boundaries: {issues[:12]}'
    )

    assert trace[-1]['values'] == pytest.approx(quiet, rel=1e-12, abs=1e-12), (
        'Pacing the value edits must preserve the settled scientific result of the same Auto fit'
    )
    reference = shown.fit_report(ordinary)
    assert_report_parameters(report, reference)
    assert report_rows(report) == report_rows(reference), (
        'Showing and editing values must preserve the order, terms and outcome of each fit row'
    )
    quality = ('rp', 'rwp', 'rexp', 'reduced_chi_square')
    assert [report[key] for key in quality] == pytest.approx(
        [reference[key] for key in quality], rel=1e-10, abs=1e-12
    ), 'Showing an edit must preserve the settled scientific objective and agreement factors'
