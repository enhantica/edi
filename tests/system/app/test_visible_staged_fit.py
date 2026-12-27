"""Observe the real controls and chart model during an offline assistant fit."""

import hashlib
import json
import math
import os
import re
import shutil
import time
from contextlib import contextmanager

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
# The positive scale stays free when the background joins it. The heading names the addition.
TWO_STAGE_NAMES = [
    (1, ('scale',)),
    (2, ('background',)),
    (3, ('all kept parameters',)),
    (4, ('all parameters at once',)),
]
CLOSING_NAMES = {
    'plateau': 'All kept parameters',
    'one_fit': 'All parameters at once',
    'refit': 'All kept parameters, again',
}
CONSTANT = 'experiment.background[1].coef'
LA_ADP = 'structure.atom_sites[La].adp_iso'
PROFILE = [
    'experiment.instrument_profile.broad_lorentz_x',
    'experiment.instrument_profile.broad_lorentz_y',
]
PROBE = ROOT / 'build/app/assistant-ui-probe/assistant_real_owner_probe'
# Allow the complete multi-stage fixture and its desktop observers to settle.
PLAYBACK_SECONDS = 600
PLAYBACK_POLL_SECONDS = 0.25

# Read the same controls, parameter objects and calculated series as the QML views.
WATCH = """
(function () {
    const project = Session.project;
    const named = name => testAppObjects.snapshot().find(o => o.objectName === name);
    const button = named('statusBar.fit.button');
    const status = named('statusBar.fit.values');
    const progress = named('statusBar.fit.progress');
    const table = project.parameters;
    const pattern = project.currentExperiment.pattern;
    const watch = Qt.createQmlObject(
        'import QtQml; QtObject { property var log; property var snapshot }',
        button, 'fitSequenceObserver');
    watch.objectName = 'fitSequenceObserver';
    watch.log = {clicks: [], results: {}, statusStages: []};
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
    function snapshot() {
        const free = [];
        const independent = [];
        const values = {};
        for (let i = 0; i < table.count; ++i) {
            const item = table.item(i, 'parameter');
            values[item.path] = item.value;
            if (item.free)
                free.push(item.path);
            if (item.free && item.fittable)
                independent.push(item.path);
        }
        let curve = [];
        for (let row = 0; row < pattern.count; row += Math.max(1, Math.floor(pattern.count / 41)))
            curve.push(pattern.data(pattern.index(row, 0), 260));
        const objects = testAppObjects.snapshot();
        const chart = objects.some(o => o.objectName === 'chart' && o.visible);
        const marked = new Set();
        for (const control of objects) {
            if (!control.visible)
                continue;
            if (control.objectName.startsWith('parameters.free.') && control.checked) {
                const row = objects.find(o => o.objectName === control.objectName
                                         .replace('parameters.free.', 'parameters.row.'));
                if (row)
                    marked.add(row.path);
            } else if (control.item && typeof control.item.path === 'string'
                       && control.fit === true) {
                marked.add(control.item.path);
            }
        }
        const {aliases, constraints} = project.analysis;
        const bindings = Array.from({length: aliases.count}, (_, i) =>
            [aliases.text(i, 'id'), aliases.text(i, 'parameter')]);
        const enabled = Array.from({length: constraints.count}, (_, i) => i)
            .filter(i => constraints.text(i, 'enabled') === 'true')
            .map(i => constraints.text(i, 'expression')).sort();
        return {free: free.sort(), independent: independent.sort(),
                relations: {aliases: bindings.sort(), enabled},
                values, curve, chi: status.text, chart,
                marked: Array.from(marked).sort(),
                visible: button.visible && status.visible};
    }
    watch.snapshot = snapshot;
    watch.log.before = snapshot();
    let position = null;
    let pressed = null;
    Session.assistant.actionPointerMoved.connect(point => { position = point; });
    Session.assistant.actionPointerPressed.connect(() => { pressed = position; });
    button.clicked.connect(() => {
        const click = snapshot();
        click.stageLabel = progress.visible ? progress.text : '';
        const point = pressed ? button.mapFromItem(null, pressed.x, pressed.y) : null;
        click.pointer = point !== null && point.x >= 0 && point.x < button.width
                        && point.y >= 0 && point.y < button.height;
        watch.log.clicks.push(click);
        pressed = null;
    });
    function recordSettledStage() {
        const stage = watch.log.clicks.length;
        if (!stage || project.fit.running)
            return;
        Qt.callLater(() => {
            if (!watch.log.results[stage] && watch.log.clicks.length === stage
                    && !project.fit.running && !project.calculating)
                watch.log.results[stage] = snapshot();
        });
    }
    project.fit.runningChanged.connect(recordSettledStage);
    project.recalculated.connect(recordSettledStage);
    return true;
})()
"""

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

CHAT_DOCUMENT_TEXT = """
(function () {
    const chat = testAppObjects.snapshot().find(o => o.objectName === 'assistant.messages');
    const items = [chat.contentItem], documents = [];
    for (let i = 0; i < items.length; ++i) {
        const row = items[i];
        if (!row.visible)
            continue;
        items.push(...row.children);
        if (typeof row.getText !== 'function' || !row.length || !row.textDocument)
            continue;
        documents.push(row.getText(0, row.length));
    }
    return documents;
})()
"""

OPEN_STANDARD_FIT_STEP = """
(function (open) {
    const step = testAppObjects.snapshot().find(o => o.visible && o.enabled
        && o.objectName === 'assistant.activity.toggle'
        && o.text.startsWith('Run the standard fit'));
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
        'import QtQml; QtObject { property var events; property var clicks }',
        button, 'fitButtonObserver');
    observer.objectName = 'fitButtonObserver';
    observer.events = [];
    observer.clicks = [];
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
    button.clicked.connect(() => {
        observer.events.push('click');
        const table = Session.project.parameters;
        const free = [];
        for (let i = 0; i < table.count; ++i) {
            const parameter = table.item(i, 'parameter');
            if (parameter.free)
                free.push(parameter.path);
        }
        observer.clicks.push({free, visible: button.visible});
    });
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


def await_playback(actor, observe):
    # Keep the application event loop free while it plays the staged actions.
    # A full inspect is useful at a boundary and expensive during playback.
    deadline = time.monotonic() + PLAYBACK_SECONDS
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
        assert native.qml(actor, WATCH), 'Observe the actual stage controls before submission'
        before = actor.command('inspect')['ui']['project']
        submit(actor)
        outcome = settle(actor)
        report = fit_report(outcome)
        actor.until(lambda row: not row['ui']['project']['calculating'])
        await_playback(actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle')
        trace = closing_trace(actor, outcome)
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


def test_each_stage_clicks_fit_once_with_just_its_own_free_boxes(two_stage_playback):
    report, trace, _, _, _ = two_stage_playback
    assert report['status'] == 'completed', (
        f'Both observable groups must reach fit settlement. Reply reason {report.get("reason")}'
    )
    clicks = trace['clicks']
    fitted = sorted([SCALE, BACKGROUND])
    expected_stages = ['scale', 'background', 'plateau', 'one_fit']
    assert [fit['stage'] for fit in report['fits']] == expected_stages, (
        'The two-stage witness runs exactly both planned fits, the plateau and one fit'
    )
    expected_clicks = len(expected_stages)
    assert len(clicks) == expected_clicks, (
        f'Expected exactly {expected_clicks} visible Fit clicks. Observed {len(clicks)}'
    )
    assert all(row['visible'] and row['pointer'] for row in clicks), (
        'Every reported fit, including plateau and closing, reaches the visible Fit button '
        'with the assistant pointer'
    )
    fit_positions = [
        i for i, event in enumerate(trace['ui']) if control_name(event) == FIT_CONTROL
    ]
    fit_events = [trace['ui'][i] for i in fit_positions]
    assert len(fit_events) == 2 * expected_clicks and all(
        visible_pair(fit_events[i : i + 2]) for i in range(0, len(fit_events), 2)
    ), 'Each reported fit has exactly one delivered Fit attempt and completion'
    scale, background = clicks[:2]
    assert [stage['tried'] for stage in report['stages'] if stage['tried']] == [
        [SCALE],
        [BACKGROUND],
    ], 'Each planned stage reports only the new direction it added'
    assert (
        [scale['marked'], background['marked']]
        == [scale['free'], background['free']]
        == [
            [SCALE],
            fitted,
        ]
    ), 'The background stage keeps the accepted scale visibly free while adding background'
    assert (
        all(click['marked'] == click['free'] == fitted for click in clicks[2:4])
        and sorted(report['one_fit']['tried']) == fitted
    ), 'Plateau and one fit must show both fitted directions checked at their own Fit clicks'
    check_undo_only_ending(report, trace, {SCALE, BACKGROUND})


def test_chat_shows_one_step_per_fitted_stage(two_stage_playback):
    report, trace, _, _, _ = two_stage_playback
    chat = trace['chat']
    assert chat is not None, 'Read the displayed assistant conversation after the fit'
    stages = [shown_stage(caption) for caption in chat if caption.casefold().startswith('step ')]
    assert sorted_stage_terms(stages) == TWO_STAGE_NAMES, (
        f'The chat must name the stage additions and both closing comparisons. Read {chat}'
    )
    check_stage_labels(trace, report['fits'])
    assert NO_ELIGIBLE_CHANGE.search(trace['chat_text']), (
        'The chat must say that no other eligible selection could be tried'
    )


def test_each_stage_updates_chi_square_and_the_pattern_before_the_next(two_stage_playback):
    _, trace, _, _, _ = two_stage_playback
    status_stages = [shown_stage(label) for label in trace['statusStages']]
    assert sorted_stage_terms(status_stages) == TWO_STAGE_NAMES, (
        'The visible status bar must name the same stage additions as the chat'
    )
    shown = [trace['results'].get(str(stage)) for stage in (1, 2)]
    assert all(
        entry and '→' in entry['chi'] and entry['visible'] and entry['chart'] for entry in shown
    ), 'Each fit shows its before-to-after chi-square alongside the pattern chart'
    comparisons = [re.search(r'(\d+(?:\.\d+)?)\s*→\s*(\d+(?:\.\d+)?)', x['chi']) for x in shown]
    assert all(match and float(match[1]) > float(match[2]) for match in comparisons), (
        'Both accepted stages lower the reduced chi-square displayed in the status bar'
    )
    assert float(comparisons[0][2]) != float(comparisons[1][2]), (
        'The two different accepted fits each publish their own final reduced chi-square'
    )
    first, second = [row['curve'] for row in shown]
    original = trace['before']['curve']
    distinct = {tuple(original), tuple(first), tuple(second)}
    assert all(
        curve and all(value is not None for value in curve)
        for curve in (
            original,
            first,
            second,
        )
    ), 'The fitted experiment must expose calculated values on its chart at each sample'
    assert len(distinct) == 3 and trace['clicks'][1]['curve'] == first, (
        'Each accepted stage replaces the visible calculated series before the next stage begins'
    )
    assert shown[0]['values'][SCALE] != trace['before']['values'][SCALE], (
        'The accepted scale is already visible at the end of the first stage'
    )
    assert shown[1]['values'][BACKGROUND] != shown[0]['values'][BACKGROUND], (
        'The background edit becomes visible when its own fit ends'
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
        held.get(path, {}).get('rule') == 'undetermined' and after[path] == (0, False)
        for path in PROFILE
    ), 'Both unobservable Lorentzian widths must be named and held at neutral zero'


def test_wholly_refused_fit_does_not_link_to_the_report_page(tmp_path):
    project = tmp_path / 'project'
    shutil.copytree(ROOT / 'tests/fixtures/fit_quality/uncertainty', project)
    # This measured window identifies neither width. Do not free its measurable background.
    with shown_fit(tmp_path, project, PROFILE, show_actions=False) as actor:
        submit(actor)
        outcome = settle(actor)
        await_playback(actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle')
        documents = report_documents(actor, tmp_path / 'refused-chat', CHAT_ROOTS)
    report = fit_report(outcome)
    assert not outcome.get('adopted') and report.get('fits') and report['status'] != 'completed', (
        'The width-only witness must run a real trial without adopting any fit result'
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
            observer = WATCH.replace(
                'watch.log.clicks.push(click);',
                """click.measurements = Array.from({length: pattern.count}, (_, i) =>
                    [257, 258, 259].map(role => pattern.data(pattern.index(i, 0), role)));
                watch.log.clicks.push(click);""",
            )
            assert native.qml(actor, observer), (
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
        assert native.qml(actor, WATCH), 'Observe the calculated pattern before and after the fit'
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
        observer = WATCH.replace('return true;', f'{interruption}\n return true;')
        assert native.qml(actor, observer), 'Arm the interruption before the visible stages begin'
        before = state(actor.command('inspect')['ui']['project'])
        submit(actor)
        await_playback(actor, stop_has_settled)
        trace = native.qml(actor, LOG)
        reply = playback_reply(actor)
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
NO_ELIGIBLE_CHANGE = re.compile(
    r'nothing (?:else|new|different) (?:could|can|could have) (?:be|been) tried'
    r'|no (?:(?:other|different|changed|new) (?:eligible |independent )?|eligible )'
    r'(?:selection|change|parameters?|directions?|free boxes|fit)\b',
    re.IGNORECASE,
)


def closing_trace(actor, outcome):
    trace = native.qml(actor, LOG)
    trace['final'] = native.qml(actor, FINAL_SNAPSHOT)
    work = json.loads(native.qml(actor, 'Session.assistant.workReportDocument()'))
    trace['ui'] = work['observations']['ui']
    trace['report_text'] = outcome.get('report_table', '')
    documents = native.qml(actor, CHAT_DOCUMENT_TEXT)
    trace['chat_text'] = ' '.join(' '.join(documents).split())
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


def sorted_stage_terms(stages):
    return [(number, tuple(sorted(terms))) for number, terms in stages]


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


def visible_pair(events):
    return (
        [event['phase'] for event in events] == ['control_attempt', 'control_completion']
        and all(
            events[0]['control'][fact].get('value') is True
            for fact in ('visible', 'enabled', 'same_window')
        )
        and events[1].get('helper_delivered', {}).get('value') is True
    )


def visible_selection_after_undo(gap, undo):
    edits = [
        (i, event) for i, event in enumerate(gap) if SELECTION_CONTROL.match(control_name(event))
    ]
    if not visible_pair(undo) or not edits or edits[0][0] <= gap.index(undo[1]):
        return False
    return any(
        control_name(first) == control_name(second) and visible_pair([first, second])
        for (_, first), (_, second) in zip(edits, edits[1:], strict=False)
    )


def closing_checkpoints(report, trace, kept_selection, trial_selection):
    names = [fit['stage'] for fit in report['fits']]
    assert names.count('plateau') == names.count('one_fit') == 1, (
        'The closing witness must have one plateau checkpoint and one comparison attempt'
    )
    plateau, comparison = names.index('plateau'), names.index('one_fit')
    assert plateau < comparison and report['one_fit']['status'] == 'rejected', (
        'The comparison must be rejected after the kept plateau checkpoint'
    )
    kept = trace['results'].get(str(plateau + 1))
    assert kept is not None and comparison < len(trace['clicks']), (
        'Observe the actual settled checkpoint and selection at the comparison click'
    )
    trial = trace['clicks'][comparison]
    assert (
        set(kept['independent']) == kept_selection
        and set(trial['independent']) == trial_selection
        and kept['relations'] == trial['relations']
    ), 'Classify recovery from the live independent boxes and active relations at both fits'
    return comparison, kept


def check_undo_only_ending(report, trace, selection):
    comparison, kept = closing_checkpoints(report, trace, selection, selection)
    assert comparison + 1 == len(report['fits']) == len(trace['clicks']), (
        'The same-selection rejection must finish without another Fit'
    )
    refits = [row for row in report['terminal_trials'] if row['name'] == 'refit']
    assert (
        len(refits) == 1
        and (refits[0]['status'], refits[0]['reason']) == ('skipped', 'same_selection')
        and refits[0]['iterations'] == 0
    ), 'The recovery row records the same-selection skip without claiming a solver attempt'
    ui = trace['ui']
    last_fit = max(i for i, event in enumerate(ui) if control_name(event) == FIT_CONTROL)
    gap = ui[last_fit + 1 :]
    undo = [event for event in gap if control_name(event) == UNDO_CONTROL]
    assert visible_pair(undo) and not any(
        SELECTION_CONTROL.match(control_name(event)) for event in gap
    ), 'The rejected same-selection comparison must end with one delivered Undo'
    final = trace['final']
    assert (
        final['independent'] == kept['independent']
        and final['relations'] == kept['relations']
        and final['values'] == pytest.approx(kept['values'], rel=1e-12, abs=1e-12)
        and final['curve'] == pytest.approx(kept['curve'], rel=1e-9, abs=1e-10)
    ), 'The final project and its calculated pattern must retain the accepted checkpoint'
    assert NO_ELIGIBLE_CHANGE.search(' '.join(trace['report_text'].split())), (
        'The fit report must say that no other eligible selection could be tried'
    )
    return comparison


def playback_gaps(fits, live, ui, *, undo_only=None):
    names = [fit['stage'] for fit in fits]
    before_relation = names.index('adp')
    missing = []
    fit_events = [(i, event) for i, event in enumerate(ui) if control_name(event) == FIT_CONTROL]
    if len(fit_events) != 2 * len(fits) or not all(
        visible_pair([event for _, event in fit_events[i : i + 2]])
        for i in range(0, len(fit_events), 2)
    ):
        missing.append(
            f'The reported {names} and any refit after the final rejection require '
            f'{len(fits)} Fit attempt/completion pairs '
            f'but the work report records {[event["phase"] for _, event in fit_events]}'
        )
    live_fits = [event for event in live if event not in {'undo_attempt', 'undo_click'}]
    if live_fits != (
        ['attempt', 'click'] * before_relation
        + ['visible_relation']
        + ['attempt', 'click'] * (len(fits) - before_relation)
    ):
        missing.append(
            f'Fit pointer moves and clicks must straddle the visible relation. Read {live}'
        )
    live_clicks = [i for i, event in enumerate(live) if event == 'click']
    live_attempts = [i for i, event in enumerate(live) if event == 'attempt']
    for i, fit in enumerate(fits):
        if i == undo_only or not fit['reason'] or fit['reason'].startswith('not_converged:'):
            continue
        next_fit = 2 * i + 2 < len(fit_events)
        if 2 * i + 1 < len(fit_events):
            begin = fit_events[2 * i + 1][0]
            end = fit_events[2 * i + 2][0] if next_fit else len(ui)
            gap = ui[begin + 1 : end]
        else:
            gap = []
        undo = [event for event in gap if control_name(event) == UNDO_CONTROL]
        live_undo = []
        if i < len(live_clicks) and i + 1 < len(live_attempts):
            live_undo = [
                event
                for event in live[live_clicks[i] + 1 : live_attempts[i + 1]]
                if event in {'undo_attempt', 'undo_click'}
            ]
        if (
            not next_fit
            or live_undo != ['undo_attempt', 'undo_click']
            or not visible_selection_after_undo(gap, undo)
        ):
            controls = [
                (event['phase'], control)
                for event in gap
                if (control := control_name(event)) == UNDO_CONTROL
                or SELECTION_CONTROL.match(control)
            ]
            missing.append(
                f'{fit["stage"]}:{fit["kind"]} needs a delivered Undo, then a visible edit, '
                f'then Fit. Read {controls}'
            )
    return missing


def check_mixed_site_playback(report, live, trace, clicks):
    assert any('Ba' in tie and 'La' in tie for tie in report.get('relations_added', ())), (
        'The LBCO fit must acquire the mixed-site Ba and La relation during the sequence'
    )
    profile = [row for row in report['stages'] if row['name'] == 'profile']
    assert any(
        row['tried'] == [PROFILE[0]] and row['accepted'] == [PROFILE[0]] for row in profile
    ), 'The X-only profile stage keeps X before the separate Y trial'
    assert any(row['tried'] == [PROFILE[1]] for row in profile), (
        'Optional Lorentz-Y is tried in its own stage and must not be added to the X stage'
    )
    fits = report['fits']
    names = [fit['stage'] for fit in fits]
    assert 'adp' in names and names[names.index('plateau') :] == [
        'plateau',
        'reintroduction',
        'one_fit',
    ], f'The held width is tried once more between the plateau and the one fit. Read {fits}'
    late = [row for row in report['terminal_trials'] if row['name'] == 'reintroduction']
    assert [(row['tried'], row['status']) for row in late] == [([PROFILE[1]], 'rejected')] and (
        late[0]['reason'].endswith(f'negative:{PROFILE[1]}')
    ), f'The late trial frees only Lorentz-Y and rejects its negative value again. Read {late}'
    assert len(clicks) == len(fits), 'Every mixed-site fit has exactly one observed Fit click'
    assert any('Ba' in tie and 'La' in tie for tie in trace['final']['relations']['enabled']), (
        'The published mixed-site checkpoint must keep the active Ba and La tie'
    )
    comparison = check_undo_only_ending(report, trace, {PROFILE[0], LA_ADP})
    missing = playback_gaps(fits, live, trace['ui'], undo_only=comparison)
    assert not missing, (
        'Every reported fit needs its own visible Fit click and every rejection needs visible '
        f'Undo and re-selection before refitting. {missing}'
    )
    assert live[-2:] == ['undo_attempt', 'undo_click'], (
        'The closing Undo must move the pointer and click the real toolbar button'
    )
    assert NO_ELIGIBLE_CHANGE.search(trace['chat_text']), (
        'The mixed-site chat must explain why the same-selection comparison ends on Undo'
    )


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
        .replace('1 0 5\n', '1 0 70\n')
        .replace('2 165 180\n', '2 125 180\n')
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
        assert native.qml(actor, WATCH), 'Observe the accepted and rejected mixed-site selections'
        submit(actor)
        outcome = settle(actor)
        report = fit_report(outcome)
        await_playback(actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle')
        events = native.qml(
            actor,
            "testAppObjects.snapshot().find(o => o.objectName === 'fitButtonObserver').events",
        )
        trace = closing_trace(actor, outcome)
        collect_stage_labels(actor, tmp_path, trace, report['fits'])
        clicks = native.qml(
            actor,
            "testAppObjects.snapshot().find(o => o.objectName === 'fitButtonObserver').clicks",
        )
    return report, events, trace, clicks


@pytest.fixture(scope='module')
def mixed_site_playback(tmp_path_factory):
    return observe_all_fit_clicks(tmp_path_factory.mktemp('mixed-site-playback'))


@pytest.fixture(scope='module')
def correlated_background_playback(tmp_path_factory):
    folder = tmp_path_factory.mktemp('correlated-background-playback')
    project = determined_pattern(folder, 'background-correlated')
    with shown_fit(folder, project, [BACKGROUND_A, BACKGROUND_B]) as actor:
        assert native.qml(actor, WATCH), 'Observe the independent background terms at each Fit'
        submit(actor)
        outcome = settle(actor)
        await_playback(actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle')
        report = fit_report(outcome)
        trace = closing_trace(actor, outcome)
        collect_stage_labels(actor, folder, trace, report['fits'])
        return report, trace


def test_rejected_one_fit_with_a_changed_selection_visibly_refits(correlated_background_playback):
    report, trace = correlated_background_playback
    kept = {BACKGROUND_A}
    both = {BACKGROUND_A, BACKGROUND_B}
    comparison, _ = closing_checkpoints(report, trace, kept, both)
    one_fit = report['one_fit']
    # The fixture has nine points at x = 80 + 0.4*i, with columns 1 and x/40 - 1.
    # Their normal matrix fixes the covariance correlation before fitting any values.
    variance = math.fsum((i / 100) ** 2 for i in range(-4, 5)) / 9
    assert (
        one_fit['reason'] == 'correlation'
        and {one_fit['pair']['first'], one_fit['pair']['second']} == both
        and one_fit['pair']['r'] == pytest.approx(-1 / math.sqrt(1 + variance), abs=1e-8)
    ), 'The closing trial must reject the independently known correlated pair'
    fits = report['fits']
    assert [fit['stage'] for fit in fits[comparison:]] == ['one_fit', 'refit'], (
        'The differing independent selection makes the recovery Fit mandatory'
    )
    refits = [row for row in report['terminal_trials'] if row['name'] == 'refit']
    assert len(refits) == 1 and refits[0]['status'] == 'accepted', (
        'The changed-selection recovery reports its adopted refit rather than a skipped row'
    )
    assert len(trace['clicks']) == len(fits) and trace['clicks'][-1]['independent'] == sorted(
        kept
    ), 'The recovery must visibly select only the retained independent background term'
    ui = trace['ui']
    positions = [i for i, event in enumerate(ui) if control_name(event) == FIT_CONTROL]
    assert len(positions) == 2 * len(fits) and all(
        visible_pair([ui[i] for i in positions[j : j + 2]]) for j in range(0, len(positions), 2)
    ), 'Every real Fit, including recovery, has one visible attempt and completion'
    gap = ui[positions[-3] + 1 : positions[-2]]
    undo = [event for event in gap if control_name(event) == UNDO_CONTROL]
    assert visible_selection_after_undo(gap, undo), (
        'Recovery must visibly Undo the comparison, change selection, and then click Fit'
    )
    assert trace['final']['values'][BACKGROUND_A] == pytest.approx(180), (
        'The retained constant equals the mean of the independently authored intensities'
    )
    assert not NO_ELIGIBLE_CHANGE.search(' '.join(trace['report_text'].split())), (
        'A report with an eligible recovery must explain the real fit it tried'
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
        await_playback(actor, lambda host: native.qml(host, OPEN_STANDARD_FIT_STEP + '(true)'))
        expanded = report_documents(actor, tmp_path / 'expanded', EXPANDED_FIT_ROOTS)
        native.qml(actor, OPEN_STANDARD_FIT_STEP + '(false)')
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


def lorentz_y_rejection(report):
    stages = [
        row
        for row in report['stages']
        if row['name'] == 'profile' and row['tried'] == [PROFILE[1]]
    ]
    reason = f'negative:{PROFILE[1]}'
    assert len(stages) == 1 and stages[0]['reason'].removeprefix('check_failed:') == reason, (
        f'The LBCO witness must reject negative Lorentz-Y in its own profile stage. Read {stages}'
    )
    return reason


def test_refits_the_rejected_profile_stage_with_lorentz_y_held(mixed_site_playback):
    report, _, trace, clicks = mixed_site_playback
    ui = trace['ui']
    reason = lorentz_y_rejection(report)
    fits = report['fits']
    trial = next(
        (
            i
            for i, fit in enumerate(fits)
            if fit['stage'] == 'profile' and fit['reason'].removeprefix('check_failed:') == reason
        ),
        None,
    )
    assert trial is not None and trial + 1 < len(fits), (
        'The rejected Lorentz-Y profile stage must report a physical trial and its held refit'
    )
    retry = trial + 1
    assert (
        fits[retry]['stage'] == 'profile'
        and fits[retry]['kind'] == 'retry'
        and PROFILE[1] in fits[retry]['held']
    ), 'The next fit in the report is the retry with the rejected Lorentz-Y direction removed'
    assert len(clicks) > retry and PROFILE[1] in clicks[trial]['free'], (
        'The rejected trial clicks Fit with Lorentz-Y free before the held retry'
    )
    assert (
        clicks[retry]['visible']
        and clicks[retry]['free']
        and (PROFILE[1] not in clicks[retry]['free'])
    ), 'The real refit must leave Lorentz-Y held while another direction is still fitted'
    fit_events = [i for i, event in enumerate(ui) if control_name(event) == FIT_CONTROL]
    assert len(fit_events) >= 2 * (retry + 1) and visible_pair([
        ui[fit_events[2 * retry]],
        ui[fit_events[2 * retry + 1]],
    ]), 'The retry must have a delivered attempt and completion on the visible Fit control'
    gap = ui[fit_events[2 * trial + 1] + 1 : fit_events[2 * retry]]
    undo = [event for event in gap if control_name(event) == UNDO_CONTROL]
    assert visible_selection_after_undo(gap, undo), (
        'The rejected width trial must visibly Undo and re-select before its Fit refit'
    )
    labels = check_stage_labels(trace, fits)
    title, note = labels[retry]
    assert labels[trial][0] == title and re.fullmatch(
        r'Step \d+: Peak broadening(?: Y)?', title
    ), 'The rejected Y trial and its retry must share the same Peak broadening heading'
    assert all(
        re.fullmatch(r'Step \d+: Peak broadening(?: [XY])?', label)
        for fit, (label, _) in zip(fits, labels, strict=True)
        if fit['stage'] == 'profile'
    ), 'Every profile click must name the Peak broadening group'
    assert re.search(r'\bY\b', note, re.IGNORECASE) and re.search(
        r'\b(?:held|holding|hold)\b', note, re.IGNORECASE
    ), 'The retry note must identify the held Lorentz-Y direction observed at the retry click'


def test_closing_fit_does_not_release_the_physically_rejected_lorentz_y(mixed_site_playback):
    report, _, _, clicks = mixed_site_playback
    lorentz_y_rejection(report)
    closing = report.get('one_fit') or {}
    assert closing.get('tried') and PROFILE[1] not in closing['tried'], (
        f'The one-fit comparison must hold the width direction rejected earlier. Read {closing}'
    )
    fits = report['fits']
    first = next((i for i, fit in enumerate(fits) if fit['stage'] == 'one_fit'), len(fits))
    assert first < len(clicks) and PROFILE[1] not in clicks[first]['free'], (
        'The closing comparison must also leave Lorentz-Y held at the real Fit click'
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
    stages = assert_report_tables(documents, fit_report(outcome))
    assert sorted_stage_terms(stages) == TWO_STAGE_NAMES, (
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
