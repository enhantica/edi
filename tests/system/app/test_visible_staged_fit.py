"""Observe the real controls and chart model during an offline assistant fit."""

import hashlib
import json
import math
import os
import re
import shutil
import time
from contextlib import contextmanager

import edi
import pytest

from tests.fixtures.assistant_sequence.determined_terms import (
    BACKGROUND_A,
    BACKGROUND_B,
    determined_pattern,
)
from tests.fixtures.assistant_sequence.finish_rule_projects import finish_rule_project
from tests.fixtures.assistant_sequence.oracles import CASES, ROOT
from tests.fixtures.assistant_sequence.sequence_rule_projects import (
    stage_rule_project,
    write_files,
)
from tests.fixtures.auto_fit_cell import projects as cell_fit
from tests.fixtures.fit_quality import negative_scale
from tests.fixtures.online_links.http import serve_online_files
from tests.integration.app.fit_report_view import (
    CARD_ROOTS,
    CHAT_ROOTS,
    EXPANDED_FIT_ROOTS,
    assert_attempt_labels,
    assert_no_parameter_listing,
    assert_report_tables,
    fit_stage_numbers,
    open_report_link,
    report_anchors,
    report_documents,
    report_link,
    report_tables,
    shown_stage,
    stage_cells,
    stage_presentation,
    text_content,
)
from tests.integration.app.test_assistant_misfit_workflow import replies
from tests.system.py import test_e11_t5_dev_native_integration as native

SCALE = 'experiment.linked_structures[lbco].scale'
BACKGROUND = 'experiment.background[3].intensity'
CLOSING_NAMES = {
    'plateau': 'All kept parameters',
    'one_fit': 'All parameters at once',
    'refit': 'All kept parameters, again',
}
CONSTANT = 'experiment.background[1].coef'
LA_ADP = 'structure.atom_sites[La].adp_iso'
MIXED_SITE_WINDOW = (70, 125)
PROFILE = [
    'experiment.instrument_profile.broad_lorentz_x',
    'experiment.instrument_profile.broad_lorentz_y',
]
PROBE = ROOT / 'build/app/assistant-ui-probe/assistant_real_owner_probe'
# Allow the complete multi-stage fixture and its desktop observers to settle.
PLAYBACK_SECONDS = 600
PLAYBACK_POLL_SECONDS = 0.25

MODEL_READBACK = """
    function selection(independent, values = null, valuePaths = null) {
        const selected = [];
        const count = table.count;
        for (let i = 0; i < count; ++i) {
            const item = table.item(i, 'parameter');
            const free = item.free && (!independent || item.fittable);
            if (!free && values === null)
                continue;
            const path = item.path;
            if (values !== null && (valuePaths === null || valuePaths.includes(path)))
                values[path] = item.value;
            if (free)
                selected.push(path);
        }
        return selected.sort();
    }
    function relations() {
        const {aliases, constraints} = project.analysis;
        const bindings = Array.from({length: aliases.count}, (_, i) =>
            [aliases.text(i, 'id'), aliases.text(i, 'parameter')]);
        const ties = Array.from({length: constraints.count}, (_, i) =>
            [constraints.text(i, 'id'), constraints.text(i, 'expression'),
             constraints.text(i, 'enabled')]);
        const enabled = ties.filter(tie => tie[2] === 'true').map(tie => tie[1]).sort();
        return {aliases: bindings.sort(), enabled, constraints: ties.sort()};
    }
"""

SCIENCE_SNAPSHOT = f"""(() => {{
    const project = Session.project;
    const table = project.parameters;
    {MODEL_READBACK}
    const values = {{}};
    const free = selection(false, values);
    return {{free, values, relations: relations()}};
}})()"""

RELATIONS_SNAPSHOT = f"""(() => {{
    const project = Session.project;
    {MODEL_READBACK}
    return relations();
}})()"""

FREE_CLICK_WATCH = r"""
    function watchFreeClicks(assistant, hit, record) {
        let point = null;
        let disconnect = () => {};
        assistant.actionPointerMoved.connect(p => { point = p; });
        assistant.actionPointerHidden.connect(() => { point = null; });
        assistant.actionPointerPressed.connect(() => {
            disconnect();
            disconnect = () => {};
            const box = testAppObjects.snapshot().find(o =>
                /^parameters\.free\.\d+$/.test(o.objectName) && o.visible && o.enabled
                && hit(o, point));
            if (!box) return;
            let row = box.parent;
            while (row && !/^parameters\.row\.\d+$/.test(row.objectName)) row = row.parent;
            if (!row || !row.parameter) return;
            const path = row.path;
            const control = box.objectName;
            const before = box.checked && row.parameter.free;
            const clicked = () => {
                disconnect();
                if (row.path === path && box.objectName === control)
                    record({path, control, before, after: box.checked || row.parameter.free});
            };
            box.clicked.connect(clicked);
            disconnect = () => { if (box) box.clicked.disconnect(clicked); };
        });
    }
"""

WATCH_SCRIPT = """
(function (scenario, paths) {
    const project = Session.project;
    const named = name => testAppObjects.snapshot().find(o => o.objectName === name);
    const button = named('statusBar.fit.button');
    const watch = Qt.createQmlObject(
        'import QtQml; QtObject { property var log; property var snapshot }',
        button, 'fitSequenceObserver');
    watch.objectName = 'fitSequenceObserver';
    watch.log = {clicks: [], results: {}};
    const table = project.parameters;
    const pattern = project.currentExperiment.pattern;
    WATCH_MODEL_READBACK
    WATCH_FREE_CLICKS

    function sampledPattern(withAxis) {
        const curve = [];
        const axis = [];
        const count = pattern.count;
        const stride = Math.max(1, Math.floor(count / 41));
        for (let row = 0; row < count; row += stride) {
            const index = pattern.index(row, 0);
            curve.push(pattern.data(index, 260));
            if (withAxis)
                axis.push(pattern.data(index, 257));
        }
        return withAxis ? {curve, axis} : {curve};
    }
    function parameterValues() {
        const values = {};
        const remaining = new Set(paths);
        const count = table.count;
        for (let i = 0; i < count && remaining.size; ++i) {
            const path = table.text(i, 'path');
            if (remaining.delete(path))
                values[path] = table.item(i, 'parameter').value;
        }
        return values;
    }
    function mixedCheckpoint(samples) {
        const values = {};
        const independent = selection(true, values);
        return {curve: samples.curve, axis: samples.axis, independent, values,
                free: selection(false), relations: relations()};
    }

    const twoStages = scenario === 'twoStages';
    const mixed = scenario === 'mixed';
    const correlated = scenario === 'correlated';
    const starts = scenario === 'starts';
    const retry = scenario === 'retry';
    const hiddenBank = scenario === 'hiddenBank';
    const observePresses = twoStages || starts || retry || hiddenBank || scenario === 'presses';
    if (scenario === 'curve') {
        watch.snapshot = () => sampledPattern(false);
        return true;
    }
    if (twoStages) {
        watch.log.before = {curve: sampledPattern(false).curve, values: parameterValues()};
        watch.snapshot = () => ({independent: selection(true)});
    } else if (mixed) {
        watch.snapshot = () => mixedCheckpoint(sampledPattern(true));
    } else if (correlated) {
        watch.snapshot = () => ({values: parameterValues()});
    } else if (starts) {
        watch.log.before = {values: parameterValues()};
    }

    const status = observePresses ? named('statusBar.fit.values') : null;
    const progress = twoStages || mixed || correlated ? named('statusBar.fit.progress') : null;
    let position = null;
    let pressed = null;
    if (twoStages) {
        watch.log.statusStages = [];
        function recordStageLabel() {
            if (!progress.visible || !progress.text.startsWith('Step '))
                return;
            const label = progress.text.split(' · ', 1)[0];
            const labels = watch.log.statusStages;
            if (!labels.length || labels[labels.length - 1] !== label)
                labels.push(label);
        }
        progress.visibleChanged.connect(recordStageLabel);
        progress.textChanged.connect(recordStageLabel);
    }
    function inside(control, scenePoint) {
        const point = scenePoint ? control.mapFromItem(null, scenePoint.x, scenePoint.y) : null;
        return point !== null && point.x >= 0 && point.x < control.width
            && point.y >= 0 && point.y < control.height;
    }
    if (mixed || retry) {
        watch.log.freeClicks = [];
        watchFreeClicks(Session.assistant, inside, event =>
            watch.log.freeClicks.push(Object.assign({afterFits: watch.log.clicks.length}, event)));
    }
    if (observePresses) {
        Session.assistant.actionPointerMoved.connect(point => { position = point; });
        Session.assistant.actionPointerPressed.connect(() => { pressed = position; });
    }
    if (hiddenBank) {
        const list = named('parameters.list');
        const filter = list.sourceModel;
        const erasers = ['parameters.clearFilters', 'parameters.clearFiltersBelow'].map(named);
        watch.snapshot = () => {
            const listed = new Set(Array.from({length: list.count}, (_, i) =>
                filter.text(i, 'path')));
            return {datablock: filter.datablockFilter, name: filter.nameFilter,
                    category: filter.categoryFilter, variability: filter.variability,
                    erasers: erasers.filter(item => item.visible).map(item => item.objectName),
                    paths: paths.filter(path => listed.has(path))};
        };
        watch.log.filterResets = [];
        for (const clear of erasers) {
            clear.clicked.connect(() => {
                const reset = {control: clear.objectName,
                               pointer: clear.visible && inside(clear, pressed),
                               beforeFits: watch.log.clicks.length};
                watch.log.filterResets.push(reset);
                Qt.callLater(() => { reset.after = watch.snapshot(); });
            });
        }
    }
    if (retry) {
        watch.snapshot = () => {
            const values = {};
            const free = selection(false, values);
            return {values, free, chi: project.fit.goodnessOfFit};
        };
        watch.log.openingValues = watch.snapshot().values;
        const undo = named('appBar.button.undo');
        let armedUndo = false;
        watch.log.undoClicks = [];
        Session.assistant.actionPointerPressed.connect(() => {
            armedUndo = undo.visible && undo.enabled && inside(undo, pressed);
        });
        undo.clicked.connect(() => {
            // The toolbar's own click handler restores the values before playback advances.
            watch.log.undoClicks.push({afterFits: watch.log.clicks.length, pointer: armedUndo,
                                       values: watch.snapshot().values});
            armedUndo = false;
            pressed = null;
        });
    }
    function displayedBoxes() {
        const rows = new Map();
        const controls = [];
        let list = null;
        for (const object of testAppObjects.snapshot()) {
            const name = object.objectName;
            if (name.startsWith('parameters.row.'))
                rows.set(name.slice('parameters.row.'.length), object);
            else if (name.startsWith('parameters.free.') && object.visible)
                controls.push([name.slice('parameters.free.'.length), object]);
            else if (name === 'parameters.list')
                list = object;
        }
        const boxes = [];
        for (const [index, control] of controls) {
            const row = rows.get(index);
            if (row)
                boxes.push([row.path, control.checked]);
        }
        return {boxes, list};
    }
    function rowBox(item, name) {
        if (item.objectName === name)
            return item;
        for (const child of item.children) {
            const box = rowBox(child, name);
            if (box)
                return box;
        }
        return null;
    }
    // Reveal the current selection in the real table without changing any Free flags.
    function selectedBoxes(list) {
        if (!list || !list.visible)
            return [];
        const filter = list.sourceModel;
        const saved = [filter.datablockFilter, filter.categoryFilter,
                       filter.nameFilter, filter.variability, list.contentY];
        try {
            filter.clearFilters();
            filter.variability = 1; // Free in the production Parameters picker.
            list.forceLayout();
            list.positionViewAtBeginning();
            list.forceLayout();
            const boxes = [];
            const count = list.count;
            for (let index = 0; index < count; ++index) {
                const row = list.itemAtIndex(index);
                const box = row && rowBox(row, 'parameters.free.' + index);
                if (!box || !box.visible || box.width <= 0 || box.height <= 0)
                    continue;
                let exposed = true;
                for (let parent = box.parent; parent; parent = parent.parent) {
                    if (!parent.clip)
                        continue;
                    const center = box.mapToItem(parent, box.width / 2, box.height / 2);
                    exposed = center.x >= 0 && center.x < parent.width
                           && center.y >= 0 && center.y < parent.height;
                    if (!exposed)
                        break;
                }
                if (exposed)
                    boxes.push([row.path, box.checked]);
            }
            return boxes;
        } finally {
            [filter.datablockFilter, filter.categoryFilter,
             filter.nameFilter, filter.variability] = saved;
            list.forceLayout();
            list.contentY = saved[4];
        }
    }
    button.clicked.connect(() => {
        const click = {};
        if (progress)
            click.stageLabel = progress.visible ? progress.text : '';
        if (observePresses) {
            click.visible = button.visible && (hiddenBank || status.visible);
            click.pointer = inside(button, pressed);
            pressed = null;
        }
        if (twoStages) {
            if (watch.log.clicks.length === 1) {
                click.values = {};
                click.curve = sampledPattern(false).curve;
            }
            click.free = selection(false, click.values || null, paths);
            const {boxes, list} = displayedBoxes();
            click.boxes = boxes;
            click.selectedBoxes = selectedBoxes(list);
        } else if (retry) {
            Object.assign(click, watch.snapshot());
        } else if (observePresses) {
            if (starts && !watch.log.clicks.length)
                click.values = {};
            click.free = selection(false, click.values || null, paths);
        } else if (mixed) {
            click.values = {};
            click.free = selection(false, click.values);
            click.visible = button.visible;
            click.relations = relations();
        } else if (correlated) {
            click.independent = selection(true);
        } else if (scenario === 'download' && !watch.log.clicks.length) {
            click.visible = button.visible && named('statusBar.fit.values').visible;
            click.measurements = Array.from({length: pattern.count}, (_, i) => {
                const index = pattern.index(i, 0);
                return [257, 258, 259].map(role => pattern.data(index, role));
            });
        }
        watch.log.clicks.push(click);
    });

    if (twoStages || mixed || retry) {
        let scheduled = false;
        function recordSettledStage() {
            const stage = watch.log.clicks.length;
            if (!stage || (twoStages && stage > 2) || project.fit.running
                    || scheduled || watch.log.results[stage])
                return;
            scheduled = true;
            Qt.callLater(() => {
                scheduled = false;
                if (watch.log.clicks.length !== stage || project.fit.running
                        || (!retry && project.calculating))
                    return;
                if (retry) {
                    watch.log.results[stage] = watch.snapshot();
                    return;
                }
                const samples = sampledPattern(mixed);
                if (!samples.curve.some(Number.isFinite))
                    return;
                if (mixed) {
                    watch.log.results[stage] = mixedCheckpoint(samples);
                } else {
                    const chart = testAppObjects.snapshot()
                        .some(o => o.objectName === 'chart' && o.visible);
                    watch.log.results[stage] = {
                        curve: samples.curve, values: stage === 1 ? parameterValues() : {},
                        chi: status.text, visible: button.visible && status.visible, chart,
                    };
                }
            });
        }
        project.fit.runningChanged.connect(recordSettledStage);
        if (!retry)
            project.recalculated.connect(recordSettledStage);
    }
    WATCH_INTERRUPTION
    return true;
})
"""


def watch_script(scenario, paths=(), *, interruption=''):
    script = WATCH_SCRIPT.replace('WATCH_MODEL_READBACK', MODEL_READBACK)
    script = script.replace('WATCH_FREE_CLICKS', FREE_CLICK_WATCH)
    return script.replace('WATCH_INTERRUPTION', interruption) + (
        f'({json.dumps(scenario)}, {json.dumps(paths)})'
    )


FIT_STATUS_SPACING = """
(function () {
    const bar = testAppObjects.snapshot().find(o => o.objectName === 'statusBar.fit.values');
    const items = bar.children.filter(item => item.visible && item.keyIcon
        && item.contentItem && item.contentItem.children.length >= 3);
    const icon = item => item.contentItem.children[0];
    const value = item => item.contentItem.children[2].children[0];
    const gaps = items.slice(1).map((next, i) => {
        const right = value(items[i]);
        return icon(next).mapToItem(bar, icon(next).leftPadding, 0).x
            - right.mapToItem(bar, right.width, 0).x;
    });
    return {
        expected: bar.spacing,
        gaps,
        items: items.map(item => ({
            label: item.keyText, value: item.valueText, padding: icon(item).leftPadding,
        })),
    };
})()
"""

STOP_ON_FINAL_CALCULATION = """
    const fit = project.fit;
    fit.stepTextChanged.connect(() => {
        if (!watch.log.clicks.length || !fit.running
                || !fit.stepText.startsWith('Finishing') || watch.log.stop)
            return;
        const stop = named('assistant.stopVisibleAction');
        if (!stop || !stop.visible || !stop.enabled)
            return;
        watch.log.stop = {step: fit.stepText, fits: watch.log.clicks.length};
        stop.clicked();
    });
"""

STOP_ON_PRESSED_FIT = """
    button.clicked.connect(() => {
        const stop = named('assistant.stopVisibleAction');
        if (watch.log.stop || !project.fit.running || !stop || !stop.visible || !stop.enabled)
            return;
        watch.log.stop = {fits: watch.log.clicks.length};
        stop.clicked();
    });
"""

EDIT_DURING_TICK = """
    const scale = Array.from({length: table.count}, (_, i) => table.item(i, 'parameter'))
                       .find(p => p.path === SCALE_PATH);
    scale.freeChanged.connect(() => {
        if (!scale.free || watch.log.edit)
            return;
        Qt.callLater(() => {
            const stop = named('assistant.stopVisibleAction');
            if (watch.log.edit || !scale.free || !stop || !stop.visible || !stop.enabled)
                return;
            scale.value = 6.25;
            watch.log.edit = {value: scale.value, free: scale.free};
            stop.clicked();
        });
    });
""".replace('SCALE_PATH', repr(SCALE))
LOG = 'testAppObjects.snapshot().find(x => x.objectName === "fitSequenceObserver").log'
FINAL_SNAPSHOT = (
    'testAppObjects.snapshot().find(x => x.objectName === "fitSequenceObserver").snapshot()'
)
CHAT_STEPS = """
(function (expand) {
    const chat = testAppObjects.snapshot().find(o => o.objectName === 'assistant.messages');
    if (!chat || !chat.visible)
        return null;
    const rows = [chat.contentItem], folded = [], steps = [];
    for (let i = 0; i < rows.length; ++i) {
        const row = rows[i];
        if (!row.visible)
            continue;
        rows.push(...row.children);
        if (row.objectName === 'assistant.steps.toggle' && row.parent.open === false
                && row.enabled)
            folded.push(row);
        if (row.objectName === 'assistant.activity.toggle')
            steps.push({text: row.text, y: row.mapToItem(chat, 0, 0).y});
    }
    if (expand)
        folded.forEach(toggle => toggle.click());
    return steps.sort((left, right) => left.y - right.y).map(step => step.text);
})
"""

CHAT_STAGE_DETAILS = r"""
(function (prefix, open) {
    const step = testAppObjects.snapshot().find(o => o.visible && o.enabled
        && o.objectName === 'assistant.activity.toggle' && o.text.startsWith(prefix));
    if (!step)
        return [];
    if (open && !step.checked)
        step.click();
    let root = step;
    while (root && !root.rowId)
        root = root.parent;
    if (!root)
        return [];
    while (root.parent && root.parent.rowId === root.rowId)
        root = root.parent;
    const heading = step.text.split(' · ', 1)[0].split(': χ² ', 1)[0];
    const items = [root], lines = [];
    for (let i = 0; i < items.length; ++i) {
        const row = items[i];
        if (!row.visible || row === step)
            continue;
        items.push(...row.children);
        const text = typeof row.getText === 'function' && row.length
            ? row.getText(0, row.length) : row.text;
        if (typeof text === 'string') {
            for (const line of text.split(/\r?\n|\u2028|\u2029/)) {
                const part = line.trim();
                if (part.startsWith(prefix))
                    lines.push(part);
                else if (/^(retry|cell[- ]first)\b/i.test(part))
                    lines.push(heading + ' · ' + part);
            }
        }
    }
    return lines;
})
"""

OPEN_AUTO_FIT_STEP = """
(function (open) {
    const step = testAppObjects.snapshot().find(o => o.visible && o.enabled
        && o.objectName === 'assistant.activity.toggle'
        && o.text === 'Run Auto fit');
    if (!step)
        return false;
    if (step.checked !== open)
        step.click();
    return step.checked === open;
})
"""

FIT_BUTTON_EVENTS = """
(function () {
    const named = name => testAppObjects.snapshot().find(o => o.objectName === name);
    const button = named('statusBar.fit.button');
    const undo = named('appBar.button.undo');
    const assistant = Session.assistant;
    const constraints = Session.project.analysis.constraints;
    if (!button || !undo || constraints.count !== 0)
        return false;
    const observer = Qt.createQmlObject(
        'import QtQml; QtObject { property var events }',
        button, 'fitButtonObserver');
    observer.objectName = 'fitButtonObserver';
    observer.events = [];
    let position = null;
    let sawRelation = false;
    function reached(control) {
        const point = position ? control.mapFromItem(null, position.x, position.y) : null;
        return control.visible && control.enabled && point
            && point.x >= 0 && point.x < control.width && point.y >= 0 && point.y < control.height;
    }
    assistant.actionPointerMoved.connect(point => { position = point; });
    assistant.actionPointerHidden.connect(() => { position = null; });
    assistant.actionPointerPressed.connect(() => {
        if (reached(button))
            observer.events.push('attempt');
        if (reached(undo))
            observer.events.push('undo_attempt');
        position = null;
    });
    button.clicked.connect(() => { observer.events.push('click'); });
    undo.clicked.connect(() => { observer.events.push('undo_click'); });
    constraints.countChanged.connect(() => {
        if (!sawRelation && constraints.count > 0) {
            sawRelation = true;
            const list = named('constraints.list');
            observer.events.push(list && list.visible ? 'visible_relation' : 'relation');
        }
    });
    return true;
})()
"""


def fitted_project(tmp_path):
    source = CASES / 'pd-neut-cwl_lbco-hrpt/project'
    project = tmp_path / 'project'
    shutil.copytree(source, project)
    experiment = project / 'experiments/hrpt.edi'
    header, data = experiment.read_text(encoding='utf-8').split('_data.intensity_meas_su\n', 1)
    # Keep several peaks and the independent line-segment background direction in view.
    rows = [
        line for line in data.splitlines() if line.strip() and 45 <= float(line.split()[0]) <= 67
    ]
    header = header.replace('lbco 9()', 'lbco 4').replace('3 50 160.0()', '3 50 80.0')
    experiment.write_text(
        f'{header}_data.intensity_meas_su\n' + '\n'.join(rows) + '\n', encoding='utf-8'
    )
    return project


@contextmanager
def shown_fit(tmp_path, project, subset, *, show_actions=True):
    host = tmp_path / 'host'
    host.mkdir()
    binary = os.environ.get('EDI_ASSISTANT_UI_PROBE', str(PROBE))
    givens = {'subset': subset} if subset is not None else {}
    call = native.tool_call('run_fit_sequence', 'visible-fit', givens=givens)
    turns = [[{'message_stream': {'chunk': 'I will run the staged fit.', 'count': 1}}, call]]
    actor = native.MainActor(binary, host, {'turns': turns}, show_actions)
    try:
        actor.command('resize', width=1400)
        assert actor.command('open', path=str(project))['reply']['opened'], (
            'The test must open the authored fitting project in the desktop app'
        )
        actor.until(lambda row: not row['ui']['project']['calculating'])
        actor.connect()
        assert actor.last['ui']['show_actions'] is show_actions and native.qml(
            actor,
            "testAppObjects.snapshot().some(o => o.objectName === 'assistant.showActions'"
            f' && o.visible && o.checked === {json.dumps(show_actions)})',
        ), 'The controller and visible chat switch must agree on the authored Show actions mode'
        yield actor
    finally:
        actor.close()


def submit(actor):
    actor.until(lambda _row: native.qml(actor, 'Session.assistant.draftAdmissionReady'))
    assert native.qml(actor, 'Session.assistant.submitDraft("Run the standard fit.")'), (
        'The draft must submit the deterministic offline assistant tool call'
    )


def playback_reply(actor):
    sent = actor.trace.with_suffix('.sent.jsonl')
    return replies(actor).get('visible-fit') if sent.exists() else None


def await_playback(actor, observe, *, seconds=PLAYBACK_SECONDS):
    # Keep the application event loop free while it plays the staged actions.
    # A full inspect is useful at a boundary and expensive during playback.
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        assert actor.process.poll() is None, 'The desktop host must stay alive through playback'
        if observed := observe(actor):
            return observed
        time.sleep(PLAYBACK_POLL_SECONDS)
    raise AssertionError('The desktop fixture exceeded its staged-fit playback observation budget')


def settle(actor):
    # A refused fit can deliver its reply before the surrounding assistant turn becomes idle.
    return await_playback(actor, playback_reply)['value']


def stop_has_settled(actor):
    if not native._session_wire(actor, 'turn/start'):
        return False
    if not playback_reply(actor) and actor.command('messages_probe')['ui']['state'] != 'idle':
        return False
    return native.qml(actor, '!Session.project.calculating && !Session.project.fit.running')


def fit_report(outcome):
    return outcome.get('report') or {
        'status': outcome['status'],
        'reason': outcome.get('message', ''),
    }


def observe_two_stages(tmp_path):
    with shown_fit(tmp_path, fitted_project(tmp_path), [SCALE, BACKGROUND]) as actor:
        assert native.qml(actor, watch_script('twoStages', [SCALE, BACKGROUND])), (
            'Observe the actual stage controls before submission'
        )
        before = actor.command('inspect')['ui']['project']
        submit(actor)
        outcome = settle(actor)
        report = fit_report(outcome)
        actor.until(lambda row: not row['ui']['project']['calculating'])
        await_playback(actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle')
        trace = closing_trace(actor)
        collect_stage_labels(actor, tmp_path, trace, report['fits'])
        current = actor.command('inspect')
        fitted = current['ui']['project']
        undo_button = native._unique_input_control(current, 'appBar.button.undo', fully=True)
        undone = None
        if undo_button is not None and undo_button['enabled']:
            actor.command('click', name='appBar.button.undo')
            actor.until(lambda row: not row['ui']['project']['calculating'])
            undone = actor.command('inspect')['ui']['project']
        return report, trace, before, fitted, undone


@pytest.fixture(scope='module')
def two_stage_playback(tmp_path_factory):
    return observe_two_stages(tmp_path_factory.mktemp('shown-two-stages'))


@pytest.fixture(scope='module')
def observations(tmp_path_factory):
    # Attribute the real desktop process lifecycles to one shared module setup.
    folder = tmp_path_factory.mktemp('shown-fit')

    def observe(case, scenario, *arguments):
        try:
            return scenario(folder / case, *arguments)
        except AssertionError as failure:
            return failure

    return {
        'linked_only': observe('linked-only', observe_linked_only),
        'stop_user_edit': observe(
            'stop-user-edit', observe_stop, [SCALE, BACKGROUND], EDIT_DURING_TICK
        ),
        'magnetic_scale': observe('magnetic-scale', observe_magnetic_relation),
    }


def observed(observations, name):
    result = observations[name]
    if isinstance(result, AssertionError):
        raise result
    return result


def selected_stage_titles(report):
    fits = report['fits']
    names = {'first_fit': 'All selected parameters at once', 'structure.scale': 'Scale'}
    titles = []
    for number, fit in zip(fit_stage_numbers(fits), fits, strict=True):
        stage = report['stages'][fit['stage_index']]
        name = names[fit['stage']]
        if fit['stage'] == 'first_fit' and stage.get('part') == 2:
            name += ', second attempt'
        titles.append(f'Step {number}: {name}')
    return titles


def test_each_stage_clicks_fit_once_with_just_its_own_free_boxes(two_stage_playback):
    report, trace, _, _, _ = two_stage_playback
    assert report['status'] == 'completed' and report['reason'] == 'first_fit', (
        'ADR-0171 keeps a successful all-selected attempt without falling back to groups'
    )
    clicks = trace['clicks']
    fitted = sorted([SCALE, BACKGROUND])
    stages = [fit['stage'] for fit in report['fits']]
    assert stages[:2] == ['first_fit', 'structure.scale'] and stages[2:] in (
        ['first_fit'],
        ['first_fit', 'first_fit'],
    ), 'The first fit varies both terms and the second attempt starts with scale alone'
    assert len(clicks) == len(stages), 'Every reported fit has one real Fit click'
    assert all(click['visible'] and click['pointer'] for click in clicks), (
        'Every reported fit reaches the visible Fit button with the assistant pointer'
    )
    events = [event for event in trace['ui'] if control_name(event) == FIT_CONTROL]
    assert len(events) == 2 * len(stages) and all(
        visible_pair(events[i : i + 2]) for i in range(0, len(events), 2)
    ), 'Every Fit click has exactly one delivered attempt and completion'
    selections = [fitted, [SCALE], *[fitted for _ in stages[2:]]]
    assert [click['free'] for click in clicks] == selections, (
        'Each click uses the exact all-selected, scale-first or full second-attempt selection'
    )
    # Playback visits categories and scrolls to the edited rows; Fit uses the whole selection.
    for click, selection in zip(clicks, selections, strict=True):
        boxes = click['boxes']
        assert boxes and boxes == [[path, path in selection] for path, _ in boxes], (
            'Every displayed Free box matches its stage selection at the actual Fit click'
        )
        assert sorted(click['selectedBoxes']) == [[path, True] for path in selection], (
            'The Free filter exposes a checked box for every selected parameter at the Fit click'
        )
    assert all(
        set(stage['tried']) == ({SCALE} if stage['name'] == 'structure.scale' else set(fitted))
        for stage in (
            report['stages'][index] for index in {fit['stage_index'] for fit in report['fits']}
        )
    ), 'Each fitted report stage names exactly the terms varied at its visible click'
    assert trace['final']['independent'] == fitted, (
        'The comparison leaves both independently fitted terms selected'
    )


def test_chat_shows_one_step_per_fitted_stage(two_stage_playback):
    report, trace, _, _, _ = two_stage_playback
    chat = trace['chat']
    assert chat is not None, 'Read the displayed assistant conversation after the fit'
    titles = [
        stage_presentation(caption)[0]
        for caption in chat
        if caption.casefold().startswith('step ')
    ]
    assert titles == list(dict.fromkeys(selected_stage_titles(report))), (
        f'The chat names each all-selected and scale-first stage in order. Read {chat}'
    )
    check_stage_labels(trace, report['fits'])


def test_each_stage_updates_chi_square_and_the_pattern_before_the_next(two_stage_playback):
    report, trace, _, _, _ = two_stage_playback
    assert trace['statusStages'] == list(dict.fromkeys(selected_stage_titles(report))), (
        'The visible status bar must name the same all-selected and scale-first stages as the chat'
    )
    shown = [trace['results'].get(str(stage)) for stage in (1, 2)]
    assert all(
        entry and '→' in entry['chi'] and entry['visible'] and entry['chart'] for entry in shown
    ), 'Each fit shows its before-to-after chi-square alongside the pattern chart'
    comparisons = [re.search(r'(\d+(?:\.\d+)?)\s*→\s*(\d+(?:\.\d+)?)', x['chi']) for x in shown]
    assert all(match and float(match[1]) > float(match[2]) for match in comparisons), (
        'The first selected fit and the scale-first fit each lower their own displayed chi-square'
    )
    assert float(comparisons[0][2]) != float(comparisons[1][2]), (
        'The two fits each publish their own final reduced chi-square'
    )
    curves = [trace['before']['curve'], *(row['curve'] for row in shown)]
    assert all(curve and all(value is not None for value in curve) for curve in curves), (
        'The fitted experiment exposes calculated values on its chart at each sample'
    )
    assert len({tuple(curve) for curve in curves}) == 3, (
        'The initial, all-selected and scale-first calculations each appear on the chart'
    )
    assert all(
        shown[0]['values'][path] != trace['before']['values'][path] for path in (SCALE, BACKGROUND)
    ), 'The first fit updates both selected values before the deliberate restart from the input'
    assert trace['clicks'][1]['values'][BACKGROUND] == trace['before']['values'][BACKGROUND], (
        'The scale-first comparison starts with the original background under ADR-0171'
    )
    assert trace['clicks'][1]['curve'] == pytest.approx(curves[0], rel=1e-9, abs=1e-10), (
        'The scale-first Fit click sees the calculated curve of the restored input'
    )


def fit_status_geometry(actor):
    def control(row, name):
        return native._unique_input_control(row, name, fully=True)

    row = actor.until(
        lambda state: control(state, FIT_CONTROL) or control(state, 'appBar.tab.analysis')
    )
    if not control(row, FIT_CONTROL):
        actor.command('click', name='appBar.tab.analysis')
    actor.until(lambda state: control(state, FIT_CONTROL))
    actor.command('click', name=FIT_CONTROL)
    await_playback(actor, lambda host: not native.qml(host, 'Session.project.fit.running'))
    actor.until(lambda row: not row['ui']['project']['calculating'])
    return native.qml(actor, FIT_STATUS_SPACING)


@pytest.fixture(scope='module')
def fit_status_playback(tmp_path_factory):
    folder = tmp_path_factory.mktemp('fit-status-spacing')
    long = finish_rule_project(folder, 'stage-ceiling')
    short = folder / 'short'
    shutil.copytree(long, short)
    control = short / 'analysis/analysis.edi'
    settings = control.read_text(encoding='utf-8')
    control.write_text(
        settings.replace('_minimizer.max_iterations 100', '_minimizer.max_iterations 1'),
        encoding='utf-8',
    )
    with shown_fit(folder, long, None, show_actions=False) as actor:
        first = fit_status_geometry(actor)
        assert actor.command('open', path=str(short))['reply']['opened'], (
            'The same desktop must open the short-fit copy of the measured powder project'
        )
        actor.until(lambda row: not row['ui']['project']['calculating'])
        second = fit_status_geometry(actor)
    return first, second


def test_fit_status_items_release_reserved_room_after_a_shorter_fit(fit_status_playback):
    for summary in fit_status_playback:
        assert len(summary['items']) >= 3, (
            'Each settled fit must show a native chi-square, iteration count and elapsed time'
        )
    counts = [
        next(item['value'] for item in summary['items'] if item['label'] == 'Iterations')
        for summary in fit_status_playback
    ]
    assert counts[0].isdigit() and counts[1] == '1' and len(counts[0]) > len(counts[1]), (
        f'The second real fit must replace a wider iteration count with one digit. Read {counts}'
    )
    for summary in fit_status_playback:
        assert summary['gaps'] == pytest.approx(
            [summary['expected']] * (len(summary['items']) - 1), abs=1
        ) and all(item['padding'] == 0 for item in summary['items']), (
            f'Settled fit items must have one status gap and no reserved room. Read {summary}'
        )


def state(project):
    return {row['path']: (row['value'], row['free']) for row in project['parameters']}


def test_one_app_undo_restores_the_original_numbers_and_free_flags(two_stage_playback):
    _, _, before, fitted, undone = two_stage_playback
    assert state(fitted) != state(before), 'Undo must be tested after an adopted visible fit'
    assert undone is not None and state(undone) == state(before), (
        'One toolbar Undo reverses the complete sequence including staged Free clicks'
    )
    assert undone['can_undo'] == before['can_undo'], (
        'Playback must leave no extra Undo entries after the adopted sequence is undone'
    )


def select_good_datablock(actor):
    picker = 'parameters.datablock'
    actor.until(lambda row: native._unique_input_control(row, 'appBar.tab.analysis', fully=True))
    actor.command('click', name='appBar.tab.analysis')
    actor.until(lambda row: native._unique_input_control(row, picker, fully=True))
    picker_item = native.control_expression(picker, exposed=True)
    choice = native.qml(
        actor, f'{picker_item}.model.findIndex(row => row.key === "experiment:good")'
    )
    assert choice is not None and choice > 0, (
        'The Datablock picker must offer the first bank apart from All datablocks'
    )
    assert native.qml(actor, f'(() => {{ {picker_item}.activated({choice}); return true; }})()'), (
        'Select the authored bank through the Datablock picker activation'
    )


RESIZE_AT_ERASER_CUE = """
    const wideEraser = named('parameters.clearFilters');
    Session.assistant.actionPointerMoved.connect(point => {
        if (watch.log.eraserResize || !wideEraser.visible || !wideEraser.enabled
                || !inside(wideEraser, point))
            return;
        const {datablock, erasers, paths} = watch.snapshot();
        watch.log.eraserResize = {
            datablock, erasers, paths, resets: watch.log.filterResets.length,
        };
        window.width = 560;
    });
"""


@pytest.mark.parametrize(
    ('search', 'layout'),
    [
        pytest.param('', 'wide', id='datablock'),
        pytest.param('calib_twotheta_offset', 'wide', id='with-search'),
        pytest.param('', 'narrow', id='narrow-datablock'),
        pytest.param('calib_twotheta_offset', 'narrow', id='narrow-with-search'),
        pytest.param('', 'resize', id='resize-at-eraser-cue'),
    ],
)
def test_shown_joint_auto_fit_reveals_parameters_in_another_datablock(tmp_path, search, layout):
    good_offset = 'experiments[good].instrument.calib_twotheta_offset'
    other_offset = 'experiments[troubled].instrument.calib_twotheta_offset'
    selected = [
        good_offset,
        other_offset,
        'structures[fe].atom_sites[Fe].adp_iso',
    ]
    project = tmp_path / 'joint-convergent'
    write_files(project, cell_fit.project_files(project.name))

    with shown_fit(tmp_path, project, selected) as actor:
        select_good_datablock(actor)
        assert native.qml(
            actor,
            watch_script(
                'hiddenBank',
                selected,
                interruption=RESIZE_AT_ERASER_CUE if layout == 'resize' else '',
            ),
        ), 'Observe the actual filter and Fit controls without changing the table selection'
        if search:
            name_field = native.control_expression('parameters.nameFilter', exposed=True)
            assert native.qml(
                actor,
                f'(() => {{ const field = {name_field}; field.text = {json.dumps(search)}; '
                'field.textEdited(); return true; })()',
            ), 'Enter the starting name filter through the visible search field'
            actor.until(lambda _row: native.qml(actor, FINAL_SNAPSHOT)['name'] == search)
        if layout == 'narrow':
            # The search box is only offered beside the chart. Retain its live filter on resize.
            actor.command('resize', width=560)
        initial = {
            'datablock': 'experiment:good',
            'name': search,
            'category': '',
            'variability': 0,
            'erasers': [
                'parameters.clearFiltersBelow' if layout == 'narrow' else 'parameters.clearFilters'
            ],
            'paths': [good_offset],
        }
        actor.until(lambda _row: native.qml(actor, FINAL_SNAPSHOT) == initial)
        before = actor.last['ui']['project']
        before_state = state(before)
        assert all(not before_state[path][1] for path in selected), (
            'The requested Free boxes must start unchecked, including the hidden offset'
        )

        submit(actor)
        outcome = settle(actor)
        report = fit_report(outcome)
        assert outcome.get('adopted') and report['status'] == 'completed', (
            f'Shown Auto fit must adopt the joint result with a selected Datablock. Got {outcome}'
        )
        await_playback(actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle')
        trace = native.qml(actor, LOG)
        if layout == 'resize':
            assert trace.get('eraserResize') == {
                'datablock': 'experiment:good',
                'erasers': ['parameters.clearFilters'],
                'paths': [good_offset],
                'resets': 0,
            }, 'The wide eraser cue must resize the window with the original filter still set'
        eraser = 'parameters.clearFilters' if layout == 'wide' else 'parameters.clearFiltersBelow'
        assert trace['filterResets'] == [
            {
                'control': eraser,
                'pointer': True,
                'beforeFits': 0,
                'after': initial
                | {'datablock': '', 'name': '', 'erasers': [eraser], 'paths': selected},
            }
        ], 'One shown Clear all filters click must reveal the requested rows before fitting'
        assert report['fitting_mode'] == 'joint' and [fit['stage'] for fit in report['fits']] == [
            'first_fit'
        ], 'The measured two-bank fixture needs one joint Fit'
        assert trace['clicks'] == [{'visible': True, 'pointer': True, 'free': selected}], (
            'The shown Fit must use exactly the requested Free boxes across both banks'
        )
        assert sorted(row['path'] for row in report['parameters']) == selected, (
            'The kept result must include both offsets and the requested atomic displacement'
        )

        fitted = actor.until(lambda row: not row['ui']['project']['calculating'])['ui']['project']
        fitted_state = state(fitted)
        assert all(fitted_state[path][1] for path in selected), (
            'The adopted joint fit must leave each of the requested boxes checked'
        )
        assert fitted_state[other_offset][0] != before_state[other_offset][0], (
            'The adopted fit must change the offset of the bank hidden at the start'
        )
        actor.command('click', name='appBar.button.undo')
        undone = actor.until(lambda row: not row['ui']['project']['calculating'])['ui']['project']
        assert state(undone) == before_state and undone['can_undo'] == before['can_undo'], (
            'One toolbar Undo must restore all values and Free flags without leaving fit edits'
        )


def observe_hand_back(tmp_path):
    project = tmp_path / 'project'
    shutil.copytree(ROOT / 'tests/fixtures/fit_quality/uncertainty', project)
    with shown_fit(tmp_path, project, [CONSTANT, *PROFILE]) as actor:
        before = state(actor.command('inspect')['ui']['project'])
        submit(actor)
        report = fit_report(settle(actor))
        after = state(actor.command('inspect')['ui']['project'])
    return report, before, after


@pytest.fixture(scope='module')
def unobservable_profile_playback(tmp_path_factory):
    return observe_hand_back(tmp_path_factory.mktemp('unobservable-profile-playback'))


def test_undetermined_profile_preserves_an_accepted_visible_background_fit(
    unobservable_profile_playback,
):
    report, before, after = unobservable_profile_playback
    assert report['status'] == 'completed', (
        'The sequence completes with its accepted background after holding undetermined widths'
    )
    assert after[CONSTANT][0] != before[CONSTANT][0], (
        'The completed sequence retains the earlier accepted background value in the desktop'
    )
    held = {row['path']: row for row in report['held']}
    assert all(
        held.get(path, {}).get('rule') == 'physical_check:width_lorentz'
        and held[path]['value'] == 0
        and after[path] == (0, False)
        for path in PROFILE
    ), 'ADR-0171 holds both widths at neutral zero when the combined fit fails the width check'


def test_wholly_refused_fit_does_not_link_to_the_report_page(tmp_path):
    project = tmp_path / negative_scale.PROJECT_NAME
    write_files(project, negative_scale.project_files(project.name))
    earlier = edi.Project.load(project)
    earlier.analysis.fit()
    earlier.save()
    # This measured window identifies neither width. Do not free its measurable background.
    with shown_fit(tmp_path, project, PROFILE, show_actions=False) as actor:
        assert native.qml(
            actor,
            "Session.project.fit.outcome !== '' && "
            'Session.project.fit.results.notes.some(note => note.title === "Not physical"'
            ' && note.text.startsWith("Scale of phase is \N{MINUS SIGN}2,"))',
        ), 'The desktop opens the previous fit with its own scale diagnostic'
        submit(actor)
        outcome = settle(actor)
        await_playback(actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle')
        documents = report_documents(actor, tmp_path / 'refused-chat', CHAT_ROOTS)
    report = fit_report(outcome)
    assert (
        not outcome.get('adopted')
        and report.get('fits')
        and report['status'] != 'completed'
        and report['project_restored']
    ), 'The width-only witness must run a real trial and restore the project'
    assert report['notes'] == [] and report['steps'], (
        'The assistant receives the refused trial steps without the previously recorded fit notes'
    )
    assert report_tables(documents), 'The refused trial must be witnessed on its rendered card'
    assert not any(report_anchors(doc) for doc in documents), (
        'A wholly refused fit report must offer no link to result values'
    )


def observe_linked_only(tmp_path):
    project = fitted_project(tmp_path)
    experiment = project / 'experiments/hrpt.edi'
    header = experiment.read_text(encoding='utf-8').partition('\nloop_\n_data.two_theta\n')[0]
    experiment.write_text(
        f'{header}\n_data_source.file_name measured.xye\n'
        '_data_source.path ../missing-measurement.xye\n',
        encoding='utf-8',
    )
    with shown_fit(tmp_path, project, [SCALE]) as actor:
        before = actor.command('inspect')['ui']['fit_starts']
        assert native.qml(
            actor,
            """(function() {
                const fit = Session.project.fit;
                const button = testAppObjects.snapshot().find(o => o.objectName ===
                                                                'statusBar.fit.button');
                const watch = Qt.createQmlObject('import QtQml; QtObject { property bool waited }',
                                                 button, 'fitDataWaitObserver');
                watch.objectName = 'fitDataWaitObserver';
                fit.waitingForDataChanged.connect(() => {
                    watch.waited = watch.waited || fit.waitingForData;
                });
                return true;
            })()""",
        ), 'Observe all data-wait transitions before the assistant submits its sequence'
        submit(actor)
        result = settle(actor)
        after = actor.command('inspect')['ui']['fit_starts']
        waited = native.qml(
            actor,
            "testAppObjects.snapshot().find(x => x.objectName === 'fitDataWaitObserver').waited",
        )
    return result, before, after, waited


def test_linked_only_input_is_refused_before_any_fit_or_data_wait(observations):
    result, before, after, waited = observed(observations, 'linked_only')
    assert result.get('status') in {'error', 'refused', 'unavailable'} and not result.get(
        'adopted'
    ), 'The assistant must refuse to fit a project whose measurements are only linked'
    report = result.get('report') or {}
    reasons = ' '.join((
        result.get('message', ''),
        result.get('reason', ''),
        report.get('reason', ''),
    ))
    assert re.search(r'linked|measured data|measurement', reasons, re.IGNORECASE), (
        'The refusal must explain the absent or only linked measurements'
    )
    assert (
        after == before
        and waited is False
        and not any(stage['tried'] for stage in result.get('report', {}).get('stages', ()))
    ), 'A linked-only project is refused before a Fit worker or data wait can start'


def test_linked_download_supplies_the_rows_at_the_first_visible_fit_press(tmp_path, monkeypatch):
    monkeypatch.setenv('EDI_CACHE_DIR', str(tmp_path / 'download-cache'))
    project = fitted_project(tmp_path)
    experiment = project / 'experiments/hrpt.edi'
    header, data = experiment.read_text(encoding='utf-8').split('\nloop_\n_data.two_theta\n', 1)
    rows = [line.split() for line in data.split('_data.intensity_meas_su\n', 1)[1].splitlines()]
    # The receipt is based on the exact bytes served at the isolated loopback address.
    payload = ''.join(' '.join(row) + '\n' for row in rows).encode()
    with serve_online_files() as (base, files, requests, _faults, _offline):
        files['/measured.xye'] = payload
        experiment.write_text(
            f'{header}\n_data_source.file_name measured.xye\n'
            f'_data_source.url {base}/measured.xye\n'
            f'_data_source.bytes {len(payload)}\n'
            f'_data_source.digest {hashlib.sha256(payload).hexdigest()}\n',
            encoding='utf-8',
        )
        with shown_fit(tmp_path, project, [SCALE]) as actor:
            assert native.qml(actor, watch_script('download')), (
                'Record the measured columns at each real Fit press'
            )
            has_measurements = native.qml(
                actor,
                """(function() {
                    const pattern = Session.project.currentExperiment.pattern;
                    return Array.from({length: pattern.count}, (_, i) =>
                        pattern.data(pattern.index(i, 0), 258)).some(Number.isFinite);
                })()""",
            )
            assert not requests and has_measurements is False, (
                'The saved link must start without downloaded measurements'
            )
            submit(actor)
            outcome = settle(actor)
            trace = native.qml(actor, LOG)
            assert requests and requests[0][0] == '/measured.xye', (
                'The shown fit must fetch the declared measurement from the loopback source'
            )
            assert trace['clicks'] and trace['clicks'][0]['visible'], (
                'The successful download must reach the first visible Fit press'
            )
            measured = trace['clicks'][0]['measurements']
            assert len(measured) == len(rows) and all(
                actual == pytest.approx([float(value) for value in expected])
                for actual, expected in zip(measured, rows, strict=True)
            ), 'The first press must already see every downloaded axis, count and uncertainty'
            assert fit_report(outcome)['fits'], 'The shown press must start an actual fit'


@pytest.mark.parametrize('show_actions', [True, False], ids=['shown', 'off'])
def test_accepted_fit_keeps_the_automatic_background_calculating(tmp_path, show_actions):
    source = ROOT / 'tests/fixtures/background_estimate/projects/fitted-auto-fast-line-segment'
    project = tmp_path / 'project'
    shutil.copytree(source, project)
    experiment = project / 'experiments/d20.edi'
    original = experiment.read_text(encoding='utf-8')
    changed = original.replace('cosio 1.5 1.0', 'cosio 0.75 1.0', 1)
    assert changed != original, 'Start the scale away from the saved background fixture value'
    experiment.write_text(changed, encoding='utf-8')
    scale = 'experiment.linked_structures[cosio].scale'
    mode = 'Session.project.currentExperiment.backgroundEstimateMode'
    with shown_fit(tmp_path, project, [scale], show_actions=show_actions) as actor:
        assert native.qml(actor, mode) == 'auto', 'The saved CoSiO background must start in auto'
        assert native.qml(actor, watch_script('curve')), (
            'Observe the calculated pattern before and after the fit'
        )
        submit(actor)
        outcome = settle(actor)
        assert outcome.get('adopted') and any(
            stage['status'] in {'accepted', 'reduced'} for stage in fit_report(outcome)['stages']
        ), 'The staged fit must accept and adopt an actual stage in each Show actions mode'
        actor.until(lambda row: not row['ui']['project']['calculating'])
        assert native.qml(actor, mode) == 'auto', (
            'Adopting a fitted result must preserve the automatic background mode'
        )
        earlier = native.qml(actor, FINAL_SNAPSHOT)
        assert earlier['curve'] and all(math.isfinite(value) for value in earlier['curve']), (
            'The accepted stage must publish a finite calculated curve with auto background'
        )
        assert native.qml(
            actor,
            f"""(() => {{
                const table = Session.project.parameters;
                const items = Array.from({{length: table.count}},
                                         (_, i) => table.item(i, 'parameter'));
                const scale = items.find(item => item.path === {json.dumps(scale)});
                if (!scale)
                    return false;
                scale.value *= 1.25;
                return true;
            }})()""",
        ), 'A real scale edit after the fit must request a new calculation'

        def changed_curve(host):
            if native.qml(host, 'Session.project.calculating'):
                return None
            curve = native.qml(host, FINAL_SNAPSHOT)['curve']
            return curve if curve != earlier['curve'] else None

        updated = await_playback(actor, changed_curve)
        assert all(math.isfinite(value) for value in updated), (
            'Editing a fitted scale must publish a new finite pattern'
        )
        assert native.qml(actor, mode) == 'auto', (
            'The recalculation must still use automatic background settings'
        )


def observe_stop(tmp_path, subset, interruption, *, project=None):
    if project is None:
        project = fitted_project(tmp_path)
    else:
        for source in project.rglob('*.edi'):
            content = source.read_bytes()
            if b'()' in content:
                source.write_bytes(content.replace(b'()', b''))
    with shown_fit(tmp_path, project, subset) as actor:
        observer = watch_script('stop', interruption=interruption)
        assert native.qml(actor, observer), 'Arm the interruption before the visible stages begin'
        before = state(actor.command('inspect')['ui']['project'])
        submit(actor)
        await_playback(actor, stop_has_settled)
        trace = native.qml(actor, LOG)
        reply = playback_reply(actor)
        if trace.get('stop') and not reply:
            # The assistant can become idle before the cancellation reply reaches the peer.
            reply = await_playback(actor, playback_reply)
        trace['report'] = reply['value'].get('report') if reply else None
        if trace['report'] and trace['report']['status'] == 'cancelled':
            await_playback(
                actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle'
            )
            documents = report_documents(actor, tmp_path / 'stopped-chat', CHAT_ROOTS)
            trace['report_links'] = [doc for doc in documents if report_anchors(doc)]
        after = state(actor.command('inspect')['ui']['project'])
    return trace, before, after


@pytest.fixture(scope='module')
def final_calculation_stop(tmp_path_factory):
    return observe_stop(
        tmp_path_factory.mktemp('final-calculation-stop'), [SCALE], STOP_ON_FINAL_CALCULATION
    )


def test_stop_during_final_calculation_cannot_publish_the_sequence(final_calculation_stop):
    trace, before, after = final_calculation_stop
    stop = trace.get('stop') or {}
    assert stop.get('step', '').startswith('Finishing'), (
        'The visible Stop must be sent while the fit reports its final calculation'
    )
    assert len(trace['clicks']) == stop['fits'], (
        'No further Fit click may occur once Stop is pressed during the final calculation'
    )
    assert after == before, (
        'Stopping during that calculation must restore the start and prevent late publication'
    )
    report = trace['report']
    assert report and report['status'] == 'cancelled' and len(report['fits']) == stop['fits'], (
        'Stop during final calculation must retain the records of the fits that already finished'
    )
    assert all(fit['reason'] != 'cancelled' for fit in report['fits']), (
        'Stopping publication must leave the outcomes of already finished fits intact'
    )
    assert not trace['report_links'], 'A stopped sequence must offer no link to result values'


@pytest.fixture(scope='module')
def pressed_fit_stop(tmp_path_factory):
    folder = tmp_path_factory.mktemp('pressed-fit-stop')
    # The measured magnetic fixture takes multiple solver iterations before it can settle.
    project = finish_rule_project(folder, 'stage-ceiling')
    moments = [
        f'structure.atom_site_moment[{atom}].crystalaxis_{component}'
        for atom, component in (('Co1', 'x'), ('Co1', 'y'), ('Co1', 'z'), ('Co2', 'y'))
    ]
    return (*observe_stop(folder, moments, STOP_ON_PRESSED_FIT, project=project), moments)


def test_stop_with_a_pressed_fit_records_the_cancelled_attempt(pressed_fit_stop):
    trace, before, after, moments = pressed_fit_stop
    assert trace.get('stop') == {'fits': 1} and len(trace['clicks']) == 1, (
        'The visible Stop must interrupt the first running Fit without a subsequent click'
    )
    assert after == before, 'Stop during the pressed Fit must restore the initial values and flags'
    report = trace['report']
    assert report and report['status'] == 'cancelled', (
        'The interrupted sequence must report its cancellation'
    )
    fits = report['fits']
    assert len(fits) == 1 and fits[-1]['reason'] == 'cancelled', (
        'Stop must keep a cancelled row for the last real Fit without appending another fit'
    )
    cancelled = fits[-1]
    assert (
        type(cancelled['stage_index']) is int
        and 0 <= cancelled['stage_index'] < len(report['stages'])
        and report['stages'][cancelled['stage_index']]['name'] == cancelled['stage'] == 'first_fit'
        and report['stages'][cancelled['stage_index']]['status'] == 'cancelled'
        and set(report['stages'][cancelled['stage_index']]['tried']) == set(moments)
        and cancelled['iterations'] in {None, 0}
    ), 'The interrupted magnetic Fit must belong to its cancelled stage and record no iterations'
    assert report.get('fits_indexed') is True, (
        'The cancelled report must declare the indices it carries for the pressed Fit'
    )
    assert not trace['report_links'], 'An interrupted Fit must offer no link to result values'


def test_stopping_after_user_value_edit_only_rolls_back_the_assistant_free_tick(observations):
    trace, before, after = observed(observations, 'stop_user_edit')
    assert trace.get('edit') == {'value': 6.25, 'free': True}, (
        'The user value edit must land while the assistant owns the transient Free flag'
    )
    assert after[SCALE] == (6.25, before[SCALE][1]), (
        'The user number survives Stop and only the playback-owned Free flag is restored'
    )


def observe_magnetic_relation(tmp_path):
    project = stage_rule_project(tmp_path, 'ceb6-full')
    subset = [
        'experiment.linked_structures[ceb6].scale',
        'experiment.linked_structures[ceb6_55_360].scale',
    ]
    with shown_fit(tmp_path, project, subset) as actor:
        assert native.qml(
            actor,
            """(function() {
                const model = Session.project.analysis.constraints;
                const button = testAppObjects.snapshot().find(o =>
                    o.objectName === 'statusBar.fit.button');
                const watch = Qt.createQmlObject('import QtQml; QtObject { property bool shown }',
                                                 button, 'fitConstraintObserver');
                watch.objectName = 'fitConstraintObserver';
                model.countChanged.connect(() => {
                    watch.shown = watch.shown || testAppObjects.snapshot().some(o =>
                        o.objectName === 'constraints.list' && o.visible);
                });
                return true;
            })()""",
        ), 'Observe the native Constraints view while the sequence adds its tie'
        submit(actor)
        report = fit_report(settle(actor))
        shown = native.qml(
            actor,
            "testAppObjects.snapshot().find(o => o.objectName === 'fitConstraintObserver').shown",
        )
    return report, shown


@pytest.mark.parametrize('kind', ['mixed_site', 'magnetic_scale'])
def test_sequence_tie_is_added_with_constraints_visible(request, kind):
    if kind == 'mixed_site':
        report, live, trace, clicks = request.getfixturevalue('mixed_site_playback')
        check_mixed_site_playback(report, live, trace, clicks)
        return
    report, shown = observed(request.getfixturevalue('observations'), kind)
    assert report.get('relations_added') and shown is True, (
        'The new relation appears in the visible Constraints table as it is added'
    )


FIT_CONTROL = 'statusBar.fit.button'
UNDO_CONTROL = 'appBar.button.undo'
SELECTION_CONTROL = re.compile(
    r'parameters\.(?:free\.\d+|freeHeader\.(?:free|fixed))$'
    r'|(?:aliases|constraints)\.(?:append|duplicate)$'
    r'|alias\.(?:id|parameter|remove)\.\d+$'
    r'|constraint\.(?:id|expression|enabled|remove)\.\d+$'
)


def closing_trace(actor):
    trace = native.qml(actor, LOG)
    trace['final'] = native.qml(actor, FINAL_SNAPSHOT)
    work = json.loads(native.qml(actor, 'Session.assistant.workReportDocument()'))
    trace['ui'] = work['observations']['ui']
    return trace


def collect_stage_labels(actor, folder, trace, fits):
    native.qml(actor, CHAT_STEPS + '(true)')
    trace['chat'] = native.qml(actor, CHAT_STEPS + '(false)')
    captions = [text for text in trace['chat'] if text.casefold().startswith('step ')]
    numbers = fit_stage_numbers(fits)
    for number in dict.fromkeys(numbers):
        prefix = f'Step {number}:'
        count = numbers.count(number)
        matching = [i for i, caption in enumerate(captions) if caption.startswith(prefix)]
        if count > 1 and len(matching) == 1:
            quoted = json.dumps(prefix)
            native.qml(actor, f'{CHAT_STAGE_DETAILS}({quoted}, true)')
            details = native.qml(actor, f'{CHAT_STAGE_DETAILS}({quoted}, false)')
            if not details:
                continue
            index = matching[0]
            if len(details) == count - 1:
                # The stage heading can describe the pooled fit, after any cell-first attempts.
                notes = [stage_presentation(detail)[1].casefold() for detail in details]
                before_retry = next(
                    (
                        i
                        for i, note in enumerate(notes)
                        if not note.startswith(('cell-first', 'cell first'))
                    ),
                    len(details),
                )
                details.insert(before_retry, captions[index])
            captions[index : index + 1] = details
    trace['chat_attempts'] = captions
    documents = report_documents(actor, folder / 'stage-report', CHAT_ROOTS)
    trace['stage_tables'] = report_tables(documents)
    trace['chat_text'] = ' '.join(' '.join(text_content(doc) for doc in documents).split())


def check_stage_labels(trace, fits):
    status = [stage_presentation(click['stageLabel']) for click in trace['clicks']]
    chat = [stage_presentation(caption) for caption in trace['chat_attempts']]
    cells = stage_cells(trace['stage_tables'])
    report = [stage_presentation(cell) for cell in cells]
    assert len(status) == len(chat) == len(report) == len(fits), (
        'Each recorded Fit click needs its own status observation, chat entry and report row. '
        f'Status {status}, chat {chat}, report {report}'
    )
    assert chat == report and [title for title, _ in status] == [title for title, _ in report], (
        'Each click must agree on its full stage heading and its chat and report note. '
        f'Status {status}, chat {chat}, report {report}'
    )
    assert_attempt_labels(cells, fits)
    for fit, (title, note), (_, status_note) in zip(fits, report, status, strict=True):
        fragments = [part.strip() for part in re.split(r'…|\.{3}', status_note) if part.strip()]
        assert status_note == note or (
            fragments and re.search('.*'.join(map(re.escape, fragments)), note)
        ), f'The shortened status note for {title} must agree with the chat and report note'
        if name := CLOSING_NAMES.get(fit['stage']):
            assert title.partition(': ')[2] == name, f'The closing click must be labelled {name}'
    return report


def control_name(event):
    return event.get('control', {}).get('name', {}).get('value') or ''


def visible_pair(events, *, enabled_at_start=True):
    facts = (
        ('visible', 'enabled', 'same_window') if enabled_at_start else ('visible', 'same_window')
    )
    return (
        [event['phase'] for event in events] == ['control_attempt', 'control_completion']
        and all(events[0]['control'][fact].get('value') is True for fact in facts)
        and events[1].get('helper_delivered', {}).get('value') is True
    )


def visible_held_selection(gap, clicks, after_fits, held):
    edits = [event for event in gap if SELECTION_CONTROL.match(control_name(event))]
    delivered = [event for event in clicks if event['afterFits'] == after_fits]
    return (
        not any(control_name(event) == UNDO_CONTROL for event in gap)
        and len(edits) == 2
        and control_name(edits[0]) == control_name(edits[1])
        and control_name(edits[0]).startswith('parameters.free.')
        and visible_pair(edits)
        and len(delivered) == 1
        and delivered[0]['control'] == control_name(edits[0])
        and held_box_click(delivered[0], held)
    )


def held_box_click(event, held):
    return (
        event['path'] == held
        and re.fullmatch(r'parameters\.free\.\d+', event['control']) is not None
        and event['before'] is True
        and event['after'] is False
    )


def check_mixed_site_playback(report, live, trace, clicks):
    assert any('Ba' in tie and 'La' in tie for tie in report['relations_added']), (
        'The LBCO fit adds the mixed-site Ba and La displacement relation'
    )
    # ADR-0171 fits the chosen widths and displacement together. ADR-0124 puts
    # the relation onto the project before the Fit that uses it.
    fits = report['fits']
    assert set(clicks[0]['free']) == {*PROFILE, LA_ADP}, (
        'The first visible click fits X and Y together with the independent La displacement'
    )
    live_fits = [event for event in live if event not in {'undo_attempt', 'undo_click'}]
    assert live_fits == ['visible_relation', *(['attempt', 'click'] * len(fits))], (
        'The Constraints table shows the new relation before the real Fit pointer attempts'
    )
    assert len(clicks) == len(fits), 'Every mixed-site fit has exactly one observed Fit click'
    assert any('Ba' in tie and 'La' in tie for tie in trace['final']['relations']['enabled']), (
        'The published mixed-site result keeps the Ba and La tie active'
    )
    assert [fit['stage'] for fit in fits[:2]] == ['first_fit', 'first_fit'], (
        'The nonphysical member is held on the retry of the combined trial'
    )
    events = [event for event in trace['ui'] if control_name(event) == FIT_CONTROL]
    assert len(events) == 2 * len(fits) and all(
        visible_pair(events[i : i + 2]) for i in range(0, len(events), 2)
    ), 'Every mixed-site fit has exactly one delivered Fit attempt and completion'


def mixed_site_project(tmp_path):
    project = tmp_path / 'project'
    shutil.copytree(CASES / 'pd-neut-cwl_lbco-hrpt/project', project)
    # The submitted subset supplies the Free directions. Start with unchecked
    # boxes so playback visits the physical trial and relation, without first
    # undoing the catalogue's unrelated Free selections one by one.
    for source in project.rglob('*.edi'):
        content = source.read_bytes()
        if b'()' in content:
            source.write_bytes(content.replace(b'()', b''))
    analysis = project / 'analysis/analysis.edi'
    header = analysis.read_text(encoding='utf-8').partition('\nloop_\n_alias.id')[0]
    analysis.write_text(header + '\n', encoding='utf-8')
    experiment = project / 'experiments/hrpt.edi'
    text = experiment.read_text(encoding='utf-8')
    # Keep measured HRPT points. A broader Gaussian start in this window makes
    # the unconstrained profile trial reach the Lorentz-Y width check.
    experiment.write_text(
        text
        .replace('1 0 5\n', f'1 0 {MIXED_SITE_WINDOW[0]}\n')
        .replace('2 165 180\n', f'2 {MIXED_SITE_WINDOW[1]} 180\n')
        .replace(
            '_instrument_profile.broad_gauss_w 0.1()', '_instrument_profile.broad_gauss_w 0.25'
        ),
        encoding='utf-8',
    )
    return project


def observe_all_fit_clicks(tmp_path):
    with shown_fit(tmp_path, mixed_site_project(tmp_path), [*PROFILE, LA_ADP]) as actor:
        assert native.qml(actor, FIT_BUTTON_EVENTS), (
            'Observe the native Fit button and Constraints model before starting the sequence'
        )
        assert native.qml(actor, watch_script('mixed', [PROFILE[1]])), (
            'Observe the accepted and rejected mixed-site selections'
        )
        submit(actor)
        outcome = settle(actor)
        report = fit_report(outcome)
        await_playback(actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle')
        actor.until(lambda row: not row['ui']['project']['calculating'])
        events = native.qml(
            actor,
            "testAppObjects.snapshot().find(o => o.objectName === 'fitButtonObserver').events",
        )
        trace = closing_trace(actor)
        collect_stage_labels(actor, tmp_path, trace, report['fits'])
        trace['report_text'] = outcome['report_table']
    return report, events, trace, trace['clicks']


@pytest.fixture(scope='module')
def mixed_site_playback(tmp_path_factory):
    return observe_all_fit_clicks(tmp_path_factory.mktemp('mixed-site-playback'))


@pytest.fixture(scope='module')
def correlated_background_playback(tmp_path_factory):
    folder = tmp_path_factory.mktemp('correlated-background-playback')
    project = determined_pattern(folder, 'background-correlated')
    with shown_fit(folder, project, [BACKGROUND_A, BACKGROUND_B]) as actor:
        assert native.qml(actor, watch_script('correlated', [BACKGROUND_A, BACKGROUND_B])), (
            'Observe the independent background terms at each Fit'
        )
        submit(actor)
        outcome = settle(actor)
        await_playback(actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle')
        report = fit_report(outcome)
        trace = closing_trace(actor)
        collect_stage_labels(actor, folder, trace, report['fits'])
        trace['report_text'] = outcome['report_table']
        return report, trace


def test_rejected_one_fit_with_a_changed_selection_visibly_refits(correlated_background_playback):
    report, trace = correlated_background_playback
    both = {BACKGROUND_A, BACKGROUND_B}
    # ADR-0171 keeps a successful all-selected fit. These background terms are
    # determined even though their authored 1 and x/40 - 1 columns correlate.
    stages = report['stages']
    assert [(stage['name'], stage['status']) for stage in stages] == [('first_fit', 'accepted')], (
        'A determined background pair is fitted together with no plateau or recovery fit'
    )
    pair = stages[0]['pair']
    variance = math.fsum((i / 100) ** 2 for i in range(-4, 5)) / 9
    assert {pair['first'], pair['second']} == both and pair['r'] == pytest.approx(
        -1 / math.sqrt(1 + variance), abs=1e-8
    ), 'The first fit reports the correlation fixed by the independent normal matrix'
    fits = report['fits']
    assert [(fit['stage'], fit['reason']) for fit in fits] == [('first_fit', '')], (
        'The accepted background fit records exactly one successful native attempt'
    )
    assert len(trace['clicks']) == 1 and trace['clicks'][0]['independent'] == sorted(both), (
        'The visible first fit must vary both independently determined background terms'
    )
    events = [event for event in trace['ui'] if control_name(event) in {FIT_CONTROL, UNDO_CONTROL}]
    assert (
        len(events) == 2
        and all(control_name(event) == FIT_CONTROL for event in events)
        and visible_pair(events)
    ), 'The accepted fit has one visible attempt and completion and needs no recovery Undo'
    values = trace['final']['values']
    assert (values[BACKGROUND_A], values[BACKGROUND_B]) == pytest.approx((100, 80)), (
        'The fitted background keeps the authored intercept and slope despite their correlation'
    )
    assert 'the result before it stands' not in trace['report_text'], (
        'An accepted first fit must not be described as a rejected closing trial'
    )
    check_stage_labels(trace, fits)


def observe_cosio_fit(tmp_path):
    source = ROOT / 'docs/user/cli/pd-neut-cwl_cosio-d20/project'
    project = tmp_path / 'project'
    shutil.copytree(source, project)
    with shown_fit(tmp_path, project, None, show_actions=False) as actor:
        submit(actor)
        return settle(actor)


@pytest.fixture(scope='module')
def cosio_fit(tmp_path_factory):
    return observe_cosio_fit(tmp_path_factory.mktemp('cosio-visible-fit'))


def observe_lbco_report_chat(tmp_path):
    with shown_fit(
        tmp_path, fitted_project(tmp_path), [SCALE, BACKGROUND], show_actions=False
    ) as actor:
        submit(actor)
        outcome = settle(actor)
        await_playback(actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle')
        closing = report_documents(actor, tmp_path / 'closing', CHAT_ROOTS)
        native.qml(actor, CHAT_STEPS + '(true)')
        await_playback(actor, lambda host: native.qml(host, OPEN_AUTO_FIT_STEP + '(true)'))
        expanded = report_documents(actor, tmp_path / 'expanded', EXPANDED_FIT_ROOTS)
        native.qml(actor, OPEN_AUTO_FIT_STEP + '(false)')
        link = report_link(closing)
        active = "assistantCurrentPage.pageName === 'report'"
        already_open = native.qml(actor, active)
        opened = bool(
            not already_open
            and link
            and open_report_link(actor, link)
            and actor.until(lambda _row: native.qml(actor, active))
        )
    return outcome, closing, expanded, opened


@pytest.fixture(scope='module')
def lbco_report_chat(tmp_path_factory):
    return observe_lbco_report_chat(tmp_path_factory.mktemp('lbco-fit-report-chat'))


def test_refits_the_rejected_profile_stage_with_lorentz_y_held(mixed_site_playback):
    report, live, trace, clicks = mixed_site_playback
    fits = report['fits']
    x, y = PROFILE
    assert (fits[0]['stage'], fits[0]['reason']) == ('first_fit', f'check_failed:negative:{y}'), (
        'The all-selected trial reports the negative Lorentz-Y rather than a separate Y stage'
    )
    retry = fits[1]
    assert (retry['stage'], retry['kind'], retry['held']) == ('first_fit', 'retry', [y]), (
        'The next reported fit retries the selected group with Lorentz-Y held'
    )
    assert (
        y in clicks[0]['free'] and clicks[1]['visible'] and set(clicks[1]['free']) == {x, LA_ADP}
    ), 'The visible retry keeps X and the independent displacement free with Y held'
    assert not live[live.index('click') + 1 : live.index('attempt', live.index('click') + 1)], (
        'The first retry continues its visible trial without a toolbar Undo'
    )
    ui = trace['ui']
    fit_events = [i for i, event in enumerate(ui) if control_name(event) == FIT_CONTROL]
    assert len(fit_events) >= 4 and visible_pair([ui[i] for i in fit_events[2:4]]), (
        'The held retry has one delivered attempt and completion on the visible Fit control'
    )
    gap = ui[fit_events[1] + 1 : fit_events[2]]
    assert visible_held_selection(gap, trace['freeClicks'], 1, y), (
        'The first retry visibly fixes only the held Free box without undoing the trial'
    )
    trial = trace['results'].get('1')
    assert trial and trial['values'][y] < 0 and trial['free'] == clicks[0]['free'], (
        'The published trial shows negative Lorentz-Y and its original Free boxes'
    )
    assert clicks[1]['values'] == (trial['values'] | {y: 0}), (
        'The retry keeps every shown trial value and sets only the held Lorentz-Y to zero'
    )
    assert clicks[1]['relations'] == trial['relations'] == clicks[0]['relations'], (
        'The retry keeps the original aliases and constraints from the trial'
    )
    labels = check_stage_labels(trace, fits)
    title, note = labels[1]
    assert labels[0][0] == title == 'Step 1: All selected parameters at once', (
        'The rejected fit and its retry share the All selected parameters heading'
    )
    assert re.search(r'\bY\b', note, re.IGNORECASE) and re.search(
        r'\b(?:held|holding|hold)\b', note, re.IGNORECASE
    ), 'The retry note names the held Lorentz-Y direction seen at the retry click'


def check_closing_rollbacks(live, trace, late, fit_count):
    live_clicks = [i for i, event in enumerate(live) if event == 'click']
    assert len(live_clicks) == fit_count, 'Every trial reaches the visible Fit button'
    assert live[live_clicks[late] + 1 :] == [
        'attempt',
        'click',
        'undo_attempt',
        'undo_click',
    ], 'The held retry continues the closing trial, and its rejection delivers the real Undo'
    ui = trace['ui']
    fit_events = [i for i, event in enumerate(ui) if control_name(event) == FIT_CONTROL]
    assert len(fit_events) == 2 * fit_count, 'The work report records each actual Fit'
    gap = ui[fit_events[-3] + 1 : fit_events[-2]]
    assert visible_held_selection(gap, trace['freeClicks'], fit_count - 1, PROFILE[1]), (
        'The closing trial continues with one delivered Free-box change and no intervening Undo'
    )
    tail = ui[fit_events[-1] + 1 :]
    undo = [event for event in tail if control_name(event) == UNDO_CONTROL]
    assert visible_pair(undo, enabled_at_start=False) and not any(
        SELECTION_CONTROL.match(control_name(event)) for event in tail
    ), 'The closing retry delivers Undo to the toolbar with no further selection edit'


def test_closing_fit_does_not_release_the_physically_rejected_lorentz_y(mixed_site_playback):
    report, live, trace, clicks = mixed_site_playback
    x, y = PROFILE
    fits = report['fits']
    # ADR-0171 §12 asks held terms again at the end and retains a physical result.
    late = next((i for i, fit in enumerate(fits) if fit['stage'] == 'weak_terms'), None)
    assert late is not None and late > 0 and not fits[late - 1]['reason'], (
        'The closing check follows an accepted visible fit'
    )
    assert [(fit['kind'], fit['reason']) for fit in fits[late:]] == [
        ('first', f'check_failed:negative:{y}'),
        ('retry', 'not_lower'),
    ], 'The closing trial rejects negative Y and its one held retry keeps no new result'
    assert [set(click['free']) for click in clicks[late:]] == [{x, y, LA_ADP}, {x, LA_ADP}], (
        'The closing trial and its retry use the intended visible Free boxes'
    )
    assert trace['clicks'][late + 1]['values'][y] == 0, (
        'The retry starts with the rejected Lorentz-Y held at its physical limit'
    )
    check_closing_rollbacks(live, trace, late, len(fits))
    kept = trace['results'].get(str(late))
    assert kept, 'The accepted checkpoint publishes a calculated curve before the closing trial'
    fitted_curve = [
        value
        for x, value in zip(kept['axis'], kept['curve'], strict=True)
        if MIXED_SITE_WINDOW[0] < x < MIXED_SITE_WINDOW[1]
    ]
    assert len(fitted_curve) > 1 and all(
        value is not None and math.isfinite(value) for value in fitted_curve
    ), 'The kept calculation exposes finite samples throughout the fitted window'
    final = trace['final']
    held = {row['path']: row for row in report['held']}
    # The held row carries the rule and limit. The report text gives the rejected value.
    reported_y = re.search(
        rf'^{re.escape(y)} \| negative \| (\d+\.\d+) \| (-\d+\.\d+) \|',
        trace['report_text'],
        re.MULTILINE,
    )
    assert (
        held[y] == {'path': y, 'rule': 'negative', 'value': 0}
        and reported_y
        and float(reported_y[1]) == 0
        and float(reported_y[2]) < 0
    ), 'The result distinguishes the rejected negative coefficient from its physical limit'
    assert final['independent'] == kept['independent'] == sorted([x, LA_ADP]), (
        'The published fit restores the accepted independent selection'
    )
    assert final['relations'] == kept['relations'] and all(
        click['relations'] == kept['relations'] for click in trace['clicks'][late:]
    ), 'Both closing trials leave the accepted aliases and exact constraints intact'
    assert final['values'][y] == 0 and final['values'] == pytest.approx(
        kept['values'], rel=1e-12, abs=1e-12
    ), 'Undo restores all the kept values, including Lorentz-Y at zero'
    assert final['axis'] == kept['axis'] and final['curve'] == pytest.approx(
        kept['curve'], rel=1e-9, abs=1e-10
    ), 'Undo restores the calculated curve on the same axis, including its excluded gaps'
    closing = report['stages'][-1]
    assert (closing['name'], closing['status'], closing['reason'], closing['iterations']) == (
        'weak_terms',
        'skipped',
        'same_selection',
        0,
    ), 'The same-selection close records zero additional solver iterations'
    assert 'the result before it stands' in trace['report_text'], (
        'The report explains that the kept result survived the last trial'
    )
    assert 'nothing else could be tried: the last kept result stands' in trace['chat_text'], (
        'The chat explains why the final Undo leaves the last kept result in place'
    )


@pytest.mark.parametrize('witness', ['cosio_fit', 'lbco_report_chat'])
def test_fit_report_carries_all_three_agreement_factors(witness, request):
    observation = request.getfixturevalue(witness)
    outcome = observation if witness == 'cosio_fit' else observation[0]
    report = fit_report(outcome)
    assert report['status'] in {'completed', 'handed_back'}, (
        'The measured powder witness must deliver its adopted fit report'
    )
    factors = {name: report.get(name) for name in ('rp', 'rwp', 'rexp')}
    assert all(
        isinstance(value, (int, float)) and math.isfinite(value) and value > 0
        for value in factors.values()
    ), f'The report must provide finite measured Rp, Rwp and Rexp. Read {factors}'
    assert all(
        re.search(rf'\b{name}\s*:?\s*\d+(?:\.\d+)?\s*%', outcome['report_table'], re.IGNORECASE)
        for name in factors
    ), 'The textual fit report must show a numeric percentage for Rp, Rwp and Rexp'


@pytest.mark.parametrize('surface', ['closing', 'expanded'])
def test_fit_report_lists_stages_and_parameters_as_chat_tables(lbco_report_chat, surface):
    outcome, closing, expanded, report_opened = lbco_report_chat
    documents = closing if surface == 'closing' else expanded
    assert report_link(documents), f'The {surface} fit report must end with a Report page link'
    if surface == 'closing':
        assert report_opened, 'Activating the closing fit report link must open the Report page'
    report = fit_report(outcome)
    assert assert_report_tables(documents, report) == selected_stage_titles(report), (
        f'The {surface} fit report must name the same numbered stages as the fit playback'
    )


def test_chat_kept_step_names_a_correlated_offset_and_its_partner(tmp_path):
    name = 'angle-correlated'
    project = tmp_path / name
    write_files(project, cell_fit.project_files(name))
    offset, cell = (cell_fit.paths(name)[term] for term in ('zero', 'a'))
    with shown_fit(tmp_path, project, [offset, cell], show_actions=False) as actor:
        submit(actor)
        outcome = settle(actor)
        report = fit_report(outcome)
        assert report['status'] == 'completed' and any(
            step['status'] == 'accepted' and step['reason'] == f'correlated:{offset} {cell}'
            for step in report['stages']
        ), 'The offline assistant adopts a fit whose accepted step holds the correlated offset'
        await_playback(actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle')
        documents = report_documents(actor, tmp_path / 'correlated-chat', CHAT_ROOTS)
        tables = report_tables(documents)
        (steps,) = [
            table for table in tables if table and table[0] and table[0][0].lower() == 'step'
        ]
        assert any(
            'accepted' in row[-1].casefold()
            and '2θ offset (strongly correlated with a)' in row[-1]
            for row in steps[1:]
        ), 'The kept step in chat uses the Fit Results wording for both members of the pair'


def test_saved_fit_card_still_opens_the_report_page_after_reopen(tmp_path, monkeypatch):
    project = fitted_project(tmp_path)
    history = tmp_path / 'saved-fit-history.json'
    with shown_fit(tmp_path, project, [SCALE, BACKGROUND], show_actions=False) as actor:
        submit(actor)
        outcome = settle(actor)
        assert outcome.get('adopted'), 'The saved witness must first adopt a real desktop fit'
        await_playback(actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle')
        before = report_documents(actor, tmp_path / 'live-card', CHAT_ROOTS)
        link = report_link(before)
        assert link, 'The adopted fit must offer a Report link before the project is saved'
        assert actor.command('save')['reply']['saved'], 'Save the fitted project through the app'
        shutil.copyfile(native._rows_history_file(actor), history)

    # A fresh host reads the saved project and the exact native conversation archive.
    monkeypatch.setenv('EDI_TEST_ASSISTANT_RESTORE_HISTORY', str(history))
    reopened = tmp_path / 'reopened'
    reopened.mkdir()
    with shown_fit(reopened, project, None, show_actions=False) as actor:
        assert actor.last['history_restore']['exact_copy'], (
            'Restore the original native card from the session archive'
        )
        assert actor.last['ui']['fit_starts'] == 0, 'Reopen the saved result without running a fit'
        actor.until(lambda _row: native.qml(actor, CHAT_STEPS + '(true)') is not None)
        documents = report_documents(actor, reopened / 'saved-card', CHAT_ROOTS)
        assert stage_cells(report_tables(documents)) == stage_cells(report_tables(before)), (
            'The reopened card must describe the very same completed standard fit'
        )
        assert report_link(documents) == link, 'Saving and reopening must preserve the Report link'
        active = "assistantCurrentPage.pageName === 'report'"
        assert not native.qml(actor, active) and open_report_link(actor, link), (
            'Activate the reopened card link from outside the Report page'
        )
        actor.until(lambda _row: native.qml(actor, active))


def check_archived_pbso4_stages(tables):
    cells = stage_cells(tables)
    labels = [shown_stage(cell) for cell in cells]
    # The saved PbSO4 text gives nine fitted stages, two skips and one Undo line.
    assert [number for number, _ in labels] == list(range(1, 10)), (
        f'The header and the scale stage Undo line must create no additional stages. Read {cells}'
    )
    assert 'scale' in labels[0][1] and all(terms != ('stage',) for _, terms in labels), (
        f'The restored stage table must start with the scale fit and omit the header. Read {cells}'
    )
    (scale_row,) = [row for table in tables for row in table[1:] if row and row[0] == cells[0]]
    scale_text = ' '.join(scale_row)
    for token, archived in ((r'→', 54.468707), (r'\bundone trial', 91.456849)):
        match = re.search(rf'{token}\s*(\d+(?:\.\d+)?)', scale_text, re.IGNORECASE)
        assert match, 'The scale row must distinguish its retained and undone χ² values'
        displayed = match[1]
        half_last_digit = 0.5 * 10 ** -len(displayed.partition('.')[2])
        assert abs(float(displayed) - archived) <= half_last_digit + 1e-10, (
            f'The scale stage must retain the archived χ² value of {archived}'
        )
    assert re.search(
        r'\bheld:\s*(?:(?:cell(?: length)?|length)\s+)?c\b', scale_text, re.IGNORECASE
    ), 'The scale stage must name the archived held cell length c on that same row'


def test_reopened_plain_fit_report_omits_the_parameter_listing(tmp_path, monkeypatch):
    # The pre-task writer saved the plain tool report under nativeOutcome.report_table.
    # Use the fit text from the archived provider reply, inside that older row shape.
    case = 'pd-xray-cwl_pbso4-lab'
    source = ROOT / 'tests/fixtures/assistant_sequence' / case / 'chatgpt.json'
    capture = json.loads(source.read_text(encoding='utf-8'))
    (call,) = [row for row in capture['tool_calls'] if row['tool'] == 'run_fit_sequence']
    plain = call['reply']['report_table']
    assert {
        'Parameter | Start | Value | Unit | Stage',
        'Stage | Status | Chi-square before → after | Note',
    } <= set(plain.splitlines()), (
        'The older history witness must include the original stage and fitted-parameter headers'
    )
    assert re.search(r'Undid trial 91\.456849 .*retry held structure\.cell\.length_c', plain), (
        'The archived scale stage must carry its measured trial and held cell length c'
    )
    history = tmp_path / 'history.json'
    history.write_text(
        json.dumps([
            {
                'id': 'legacy-standard-fit',
                'kind': 'activity',
                'status': 'completed',
                'text': 'Run the standard fit',
                'payload': {
                    'id': 'legacy-standard-fit',
                    'type': 'toolCall',
                    'tool': 'run_fit_sequence',
                    'ediTool': 'run_fit_sequence',
                    'purpose': 'Run the standard fit',
                    'status': 'completed',
                    'nativeOutcome': {'status': 'completed', 'report_table': plain},
                },
            }
        ]),
        encoding='utf-8',
    )
    monkeypatch.setenv('EDI_TEST_ASSISTANT_RESTORE_HISTORY', str(history))
    project = tmp_path / 'project'
    shutil.copytree(CASES / case / 'project', project)
    with shown_fit(tmp_path, project, None, show_actions=False) as actor:
        assert actor.last['history_restore']['exact_copy'], (
            'Reopen the original plain-only row through the on-disk history reader'
        )
        actor.until(lambda _row: native.qml(actor, CHAT_STEPS + '(true)') is not None)
        documents = report_documents(actor, tmp_path / 'reopened-report', CARD_ROOTS)
    assert any(re.search(r'χ²|chi-square|Rwp', text_content(doc)) for doc in documents), (
        'The reopened fit step must still show its original result summary'
    )
    tables = report_tables(documents)
    check_archived_pbso4_stages(tables)
    assert_no_parameter_listing(documents, tables)
