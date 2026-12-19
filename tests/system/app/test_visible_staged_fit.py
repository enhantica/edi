"""Observe the real controls and chart model during an offline assistant fit."""

import os
import re
import shutil
from contextlib import contextmanager

import pytest

from tests.fixtures.assistant_sequence.oracles import CASES, ROOT
from tests.fixtures.assistant_sequence.sequence_rule_projects import stage_rule_project
from tests.integration.app.test_assistant_misfit_workflow import replies
from tests.system.py import test_e11_t5_dev_native_integration as native

SCALE = 'experiment.linked_structures[lbco].scale'
BACKGROUND = 'experiment.background[3].intensity'
CONSTANT = 'experiment.background[1].coef'
PROFILE = [
    'experiment.instrument_profile.broad_lorentz_x',
    'experiment.instrument_profile.broad_lorentz_y',
]
PROBE = ROOT / 'build/app/assistant-ui-probe/assistant_real_owner_probe'

# Read the same controls, parameter objects and calculated series as the QML views.
WATCH = """
(function () {
    const project = Session.project;
    const named = name => testAppObjects.snapshot().find(o => o.objectName === name);
    const button = named('statusBar.fit.button');
    const status = named('statusBar.fit.values');
    const table = project.parameters;
    const pattern = project.currentExperiment.pattern;
    const watch = Qt.createQmlObject('import QtQml; QtObject { property var log }',
                                    button, 'fitSequenceObserver');
    watch.objectName = 'fitSequenceObserver';
    watch.log = {clicks: [], results: {}};
    function snapshot() {
        const free = [];
        const values = {};
        for (let i = 0; i < table.count; ++i) {
            const item = table.item(i, 'parameter');
            values[item.path] = item.value;
            if (item.free)
                free.push(item.path);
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
        return {free: free.sort(), values, curve, chi: status.text, chart,
                marked: Array.from(marked).sort(),
                visible: button.visible && status.visible};
    }
    watch.log.before = snapshot();
    let position = null;
    let pressed = null;
    Session.assistant.actionPointerMoved.connect(point => { position = point; });
    Session.assistant.actionPointerPressed.connect(() => { pressed = position; });
    button.clicked.connect(() => {
        const click = snapshot();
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
            if (watch.log.clicks.length === stage && !project.fit.running
                    && !project.calculating)
                watch.log.results[stage] = snapshot();
        });
    }
    project.fit.runningChanged.connect(recordSettledStage);
    project.recalculated.connect(recordSettledStage);
    return true;
})()
"""

STOP_ON_FINAL_CALCULATION = """
    const fit = project.fit;
    fit.stepTextChanged.connect(() => {
        if (watch.log.clicks.length !== 1 || !fit.running
                || !fit.stepText.startsWith('Finishing') || watch.log.stop)
            return;
        const stop = named('assistant.stopVisibleAction');
        if (!stop || !stop.visible || !stop.enabled)
            return;
        watch.log.stop = fit.stepText;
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
CHAT_STEPS = """
(function () {
    const chat = testAppObjects.snapshot().find(o => o.objectName === 'assistant.messages');
    if (!chat || !chat.visible)
        return null;
    const rows = [chat.contentItem], groups = [], steps = [];
    for (let i = 0; i < rows.length; ++i) {
        const row = rows[i];
        if (!row.visible)
            continue;
        rows.push(...row.children);
        if (row.objectName === 'assistant.steps.toggle')
            groups.push(row.text);
        if (row.objectName === 'assistant.activity.toggle')
            steps.push(row.text);
    }
    return {groups, steps};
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
def shown_fit(tmp_path, project, subset):
    host = tmp_path / 'host'
    host.mkdir()
    call = native.tool_call('run_fit_sequence', 'visible-fit', givens={'subset': subset})
    binary = os.environ.get('EDI_ASSISTANT_UI_PROBE', str(PROBE))
    turns = [[{'message_stream': {'chunk': 'I will run the staged fit.', 'count': 1}}, call]]
    actor = native.MainActor(binary, host, {'turns': turns}, True)
    try:
        actor.command('resize', width=1400)
        assert actor.command('open', path=str(project))['reply']['opened'], (
            'The test must open the authored fitting project in the desktop app'
        )
        actor.until(lambda row: not row['ui']['project']['calculating'])
        actor.connect()
        assert actor.last['ui']['show_actions'] is True, (
            'The desktop controller must apply the actual Show actions setting'
        )
        yield actor
    finally:
        actor.close()


def submit(actor):
    actor.until(lambda _row: native.qml(actor, 'Session.assistant.draftAdmissionReady'))
    assert native.qml(actor, 'Session.assistant.submitDraft("Run the standard fit.")'), (
        'The draft must submit the deterministic offline assistant tool call'
    )


def settle(actor):
    native._session_completed(actor, 1, seconds=38)
    return replies(actor)['visible-fit']['value']


def observe_two_stages(tmp_path):
    with shown_fit(tmp_path, fitted_project(tmp_path), [SCALE, BACKGROUND]) as actor:
        assert native.qml(actor, WATCH), 'Observe the actual stage controls before submission'
        before = actor.command('inspect')['ui']['project']
        submit(actor)
        report = settle(actor)['report']
        actor.until(lambda row: not row['ui']['project']['calculating'])
        trace = native.qml(actor, LOG)
        trace['chat'] = native.qml(actor, CHAT_STEPS)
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
def observations(tmp_path_factory):
    # Attribute the real desktop process lifecycles to one shared module setup.
    folder = tmp_path_factory.mktemp('shown-fit')
    return {
        'two_stages': observe_two_stages(folder / 'two-stages'),
        'hand_back': observe_hand_back(folder / 'hand-back'),
        'linked_only': observe_linked_only(folder / 'linked-only'),
        'stop_calculation': observe_stop(
            folder / 'stop-calculation', [SCALE], STOP_ON_FINAL_CALCULATION
        ),
        'stop_user_edit': observe_stop(
            folder / 'stop-user-edit', [SCALE, BACKGROUND], EDIT_DURING_TICK
        ),
        'mixed_site': observe_relation(folder / 'mixed-site', 'mixed-site'),
        'magnetic_scale': observe_relation(folder / 'magnetic-scale', 'magnetic-scale'),
    }


def test_each_stage_clicks_fit_once_with_just_its_own_free_boxes(observations):
    report, trace, _, _, _ = observations['two_stages']
    assert report['status'] == 'completed', 'Both observable groups must reach fit settlement'
    assert [row['free'] for row in trace['clicks']] == [[SCALE], [BACKGROUND]], (
        'The live Free boxes match exactly the current scale or background stage at each Fit click'
    )
    trials = [stage['tried'] for stage in report['stages'] if stage['tried']]
    assert trials == [row['free'] for row in trace['clicks']], (
        'The directions tried by the fit are exactly the Free marks shown at their clicks'
    )
    assert all(row['visible'] and row['pointer'] for row in trace['clicks']), (
        'Both stage clicks reach the visible Fit control with the assistant pointer'
    )
    assert [row['marked'] for row in trace['clicks']] == [[SCALE], [BACKGROUND]], (
        'Each fitted direction is marked on its visible stage page when Fit is clicked'
    )


def test_chat_shows_one_step_per_fitted_stage(observations):
    _, trace, _, _, _ = observations['two_stages']
    chat = trace['chat']
    assert chat is not None, 'Read the displayed assistant conversation after the fit'
    assert (
        len(chat['groups']) == 1 and re.fullmatch(r'2\s+steps', chat['groups'][0], re.IGNORECASE)
        if chat['groups']
        else len(chat['steps']) == 2
    ), 'The chat presents the two fitted stages as two steps during the same turn'


def test_each_stage_updates_chi_square_and_the_pattern_before_the_next(observations):
    _, trace, _, _, _ = observations['two_stages']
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


def state(project):
    return {row['path']: (row['value'], row['free']) for row in project['parameters']}


def test_one_app_undo_restores_the_original_numbers_and_free_flags(observations):
    _, _, before, fitted, undone = observations['two_stages']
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
        report = settle(actor)['report']
        after = state(actor.command('inspect')['ui']['project'])
    return report, before, after


def test_hand_back_preserves_an_accepted_visible_background_fit(observations):
    report, before, after = observations['hand_back']
    assert report['status'] == 'handed_back', (
        'The unobservable profile directions must hand back after fitting the background'
    )
    assert after[CONSTANT][0] != before[CONSTANT][0], (
        'Hand-back retains the earlier accepted background value in the desktop'
    )
    assert all(after[path] == before[path] for path in PROFILE), (
        'The unobservable hand-back stage leaves its held values and Free flags unchanged'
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
    result, before, after, waited = observations['linked_only']
    assert result.get('status') in {'error', 'refused'} and not result.get('adopted'), (
        'The assistant must refuse to fit a project whose measurements are only linked'
    )
    assert (
        after == before
        and waited is False
        and not any(stage['tried'] for stage in result.get('report', {}).get('stages', ()))
    ), 'A linked-only project is refused before a Fit worker or data wait can start'


def observe_stop(tmp_path, subset, interruption):
    with shown_fit(tmp_path, fitted_project(tmp_path), subset) as actor:
        observer = WATCH.replace('return true;', f'{interruption}\n return true;')
        assert native.qml(actor, observer), 'Arm the interruption before the visible stages begin'
        before = state(actor.command('inspect')['ui']['project'])
        submit(actor)
        actor.until(
            lambda row: (
                row['ui']['state'] == 'idle'
                and not row['ui']['project']['calculating']
                and bool(native._session_wire(actor, 'turn/start'))
                and not native.qml(actor, 'Session.project.fit.running')
            ),
            seconds=38,
        )
        trace = native.qml(actor, LOG)
        after = state(actor.command('inspect')['ui']['project'])
    return trace, before, after


def test_stop_during_final_calculation_cannot_publish_the_sequence(observations):
    trace, before, after = observations['stop_calculation']
    assert trace.get('stop', '').startswith('Finishing'), (
        'The visible Stop must be sent during the final stage calculation'
    )
    assert after == before, (
        'Stopping during that calculation must restore the start and prevent late publication'
    )


def test_stopping_after_user_value_edit_only_rolls_back_the_assistant_free_tick(observations):
    trace, before, after = observations['stop_user_edit']
    assert trace.get('edit') == {'value': 6.25, 'free': True}, (
        'The user value edit must land while the assistant owns the transient Free flag'
    )
    assert after[SCALE] == (6.25, before[SCALE][1]), (
        'The user number survives Stop and only the playback-owned Free flag is restored'
    )


def observe_relation(tmp_path, kind):
    if kind == 'mixed-site':
        project = tmp_path / 'project'
        shutil.copytree(CASES / 'pd-neut-cwl_lbco-hrpt/project', project)
        analysis = project / 'analysis/analysis.edi'
        header, _, _ = analysis.read_text(encoding='utf-8').partition('\nloop_\n_constraint.id')
        analysis.write_text(header + '\n', encoding='utf-8')
        subset = ['structure.atom_sites[La].adp_iso']
    else:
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
        report = settle(actor)['report']
        shown = native.qml(
            actor,
            "testAppObjects.snapshot().find(o => o.objectName === 'fitConstraintObserver').shown",
        )
    return report, shown


@pytest.mark.parametrize('kind', ['mixed_site', 'magnetic_scale'])
def test_sequence_tie_is_added_with_constraints_visible(observations, kind):
    report, shown = observations[kind]
    assert report['relations_added'] and shown is True, (
        'The new relation appears in the visible Constraints table as it is added'
    )
