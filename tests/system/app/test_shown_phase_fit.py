"""Exercise the phase screen at the delivered Fit and independent solver boundaries."""

import json
import re
import sys
from itertools import pairwise

import pytest

from tests.system.app import test_shown_fit_held_values as values
from tests.system.app import test_visible_staged_fit as shown
from tests.system.py import test_e11_t5_dev_native_integration as native

pytestmark = pytest.mark.skipif(
    sys.platform != 'linux',
    reason='The solver witness uses Linux linking',
)

BEER = 'pd-neut-tof_ferrite-austenite-beer_joint'
BANKS = ('expt_n2', 'expt_s2')
CELL = 'structures[ferrite].cell.length_a'
SOLVERS = 'testAppObjects.solverCalls()'
CHAT = 'testAppObjects.shownFitChat()'
FIT = values.FIT


app_source = values.expected_app_source


def beer_project(folder):
    project = values.unchecked_project(folder, BEER)
    pattern = project / 'experiments/beer.edi'
    data = pattern.read_text()
    # Keep both measured banks and their exclusion windows. Thin only observation loops.
    sections = []
    for block in re.split(r'(?m)(?=^data_)', data)[1:]:
        before, tag, body = block.partition('_data.intensity_meas_su\n')
        observations, end, tail = body.partition('\n\n')
        rows = observations.splitlines()
        assert len(rows) > 1000 and tag, 'Both authored Beer banks must have measured observations'
        sections.append(before + tag + '\n'.join(rows[::4]) + end + tail)
    assert len(sections) == 2, 'The fixture must preserve the two original measured datasets'
    pattern.write_text(''.join(sections))
    return project


def phase_givens(*, held=False):
    if held:
        return {'subset': [CELL]}
    # Free the phase scales and a common cell direction. Background stays held.
    return {
        'subset': [
            CELL,
            *(
                f'experiments[{bank}].linked_structures[{phase}].scale'
                for bank in BANKS
                for phase in ('ferrite', 'austenite')
            ),
        ]
    }


def phase_watch(mode=''):
    script = values.WATCH.replace(
        'property var log }',
        'property var log; property bool phase; property bool result; property bool published }',
    ).replace(
        "property bool interrupted }', fit);",
        "property bool interrupted }', window.contentItem);",
    )
    return script.replace(
        '    fit.clicked.connect',
        f'    const mode = {json.dumps(mode)};\n'
        """
    const arm = () => {
        if (pressed !== fit.objectName || watch.phase) return;
        const input = testAppObjects.pendingFit();
        if (!input || input.kind !== 'scales')
            return;
        watch.phase = true;
        const eligible = input.free.some(path => path.endsWith('.scale'));
        const armed = eligible && (!mode || testAppObjects.nextSolverControl(mode));
        snapshot('phase-armed', {armed});
    };
    assistant.actionPointerPressed.connect(arm);
    project.fit.stepTextChanged.connect(() => {
        if (watch.phase && !project.fit.running && project.fit.stagedText
                && project.fit.stepText !== project.fit.stagedText)
            watch.result = true;
    });
    project.recalculated.connect(() => {
        if (watch.result && !watch.published) {
            watch.published = true;
            snapshot('phase-publication', {solverCount: testAppObjects.solverCalls().length});
        }
    });
    fit.clicked.connect""",
    )


def prepare(actor, stamp, givens, *, banks=(), mode=''):
    values.verify_app_source(actor, stamp)
    arguments = {'givens': givens}
    if banks:
        arguments['scope'] = {'experiments': list(banks)}
    actor.configure_turns([[native.tool_call('run_fit_sequence', 'visible-fit', **arguments)]])
    assert native.qml(actor, phase_watch(mode)), (
        'Observe the real Fit and Undo buttons before the phase screen starts'
    )
    before = native.qml(actor, 'testAppObjects.fitValues()')
    shown.submit(actor)
    return before


def reach_phase_boundary(actor, expression):
    def arrived(host):
        if native.qml(host, expression):
            return True
        assert shown.playback_reply(host) is None, (
            'The assistant must reach the requested phase boundary before finishing its call'
        )
        return False

    shown.await_playback(actor, arrived)


def finish(actor, folder):
    outcome = shown.settle(actor)
    shown.await_playback(
        actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle'
    )
    trace = values.read_trace(actor)
    solvers = native.qml(actor, SOLVERS)
    chat = native.qml(actor, CHAT)
    (folder / 'phase-observations.json').write_text(
        json.dumps({'trace': trace, 'solvers': solvers, 'chat': chat, 'outcome': outcome}),
        encoding='utf-8',
    )
    return trace, solvers, chat, shown.fit_report(outcome)


def phase_press(trace):
    return next((i for i, row in enumerate(trace) if row['kind'] == 'phase-armed'), None)


def delivered_fits(trace):
    return [i for i, row in enumerate(trace) if row['kind'] == 'fit' and row['pointer']]


def texts(chat):
    return [row for row in chat if row['type'] == 'fitSequenceStage']


def assert_measured_fit_count(trace, solvers, chat, report):
    # Starting scores stop before descent. A converged Fit may take zero iterations.
    attempts = [i for i, call in enumerate(solvers) if call['descent'] or call.get('fault')]
    presses = [i for i, row in enumerate(trace) if row.get('control') == FIT]
    assert len(attempts) >= 1 and len(presses) == len(delivered_fits(trace)) == len(attempts), (
        f'Every real solver attempt needs its own delivered Fit. Solver attempts {attempts}, '
        f'presses {presses}, delivered {delivered_fits(trace)}'
    )
    for click, (start, stop) in enumerate(pairwise([*presses, len(trace)])):
        first = trace[start]['solverCount']
        upper = trace[stop]['solverCount'] if stop < len(trace) else len(solvers)
        assert first <= attempts[click] < upper, (
            f'The solver attempt for Fit {click + 1} must follow that visible press'
        )
    cards = texts(chat)
    assert len(cards) == len(report.get('fits', [])) == len(attempts), (
        f'{len(attempts)} measured fits require the same number of chat steps and report rows. '
        f'Observed {len(cards)} chat steps and {len(report.get("fits", []))} report rows'
    )
    return attempts


def test_held_scales_and_background_leave_the_selected_phase_project_fit_available(
    tmp_path, app_source
):
    project = beer_project(tmp_path)
    cell = project / 'structures/ferrite.edi'
    cell.write_text(cell.read_text().replace('_cell.length_a 2.886', '_cell.length_a 2.886()'))
    with shown.shown_fit(tmp_path, project, None) as actor:
        opening = prepare(actor, app_source, phase_givens(held=True), banks=BANKS)
        trace, solvers, _, report = finish(actor, tmp_path)
    assert opening[CELL] == 2.886 and trace[0]['free'] == [CELL], (
        'The multiphase project opens with the ferrite cell selected and all other terms held'
    )
    assert phase_press(trace) is None, (
        'Held scales and background must skip the empty phase screen'
    )
    real = [call for call in solvers if call['descent']]
    clicks = delivered_fits(trace)
    results = [i for i, row in enumerate(trace) if row['kind'] == 'fit-result']
    assert len(clicks) == len(real) > 0, (
        'The selected cell fit must reach its own scientific solve through the real Fit button'
    )
    assert len(results) == len(clicks) and all(
        click < result for click, result in zip(clicks, results, strict=True)
    ), 'The selected cell fit must publish its own result after the delivered Fit click'
    assert all(set(call['provider']) == {CELL} for call in solvers if call['descent']), (
        'Only the requested cell may enter a solver when all scales and background are held'
    )
    assert report['status'] in {'completed', 'plateau'}, (
        f'The selected cell fit must finish after its own button click: {report.get("reason")}'
    )


@pytest.mark.parametrize('fault', ['refusal', 'error'])
def test_phase_fit_failure_keeps_its_own_chat_report_and_undo(tmp_path, app_source, fault):
    project = beer_project(tmp_path)
    with shown.shown_fit(tmp_path, project, None) as actor:
        prepare(actor, app_source, phase_givens(), mode=fault)
        trace, solvers, chat, report = finish(actor, tmp_path)
    marked = phase_press(trace)
    assert marked is not None and trace[marked]['armed'], 'Arm the fault on a real phase Fit press'
    presses = [i for i, event in enumerate(trace) if event.get('control') == FIT]
    ordinal = sum(press < marked for press in presses) - 1
    stop = presses[ordinal + 1] if ordinal + 1 < len(presses) else len(trace)
    boundary = trace[marked:stop]
    assert sum(row['kind'] == 'fit' and row['pointer'] for row in boundary) == 1, (
        'The solver fault must follow the actual original Fit click'
    )
    injected = [i for i, call in enumerate(solvers) if call.get('fault') == fault]
    assert injected == [trace[presses[ordinal]]['solverCount']], (
        'The requested failure must reach exactly that phase solver invocation'
    )
    rolled_back = [row for row in boundary if row['kind'] == 'undo' and row['pointer']]
    assert len(rolled_back) == 1, (
        'The delivered failed phase Fit must have one Undo of its own before another Fit'
    )
    assert rolled_back[0]['values'] == trace[marked]['values'], (
        'Undo of the failed phase Fit must restore its own numerical start'
    )
    assert_measured_fit_count(trace, solvers, chat, report)
    fit = report['fits'][ordinal]
    card = texts(chat)[ordinal]
    assert (
        fit['iterations'] in {None, 0}
        and card['status'] in {'error', 'handed_back', 'rejected'}
        and fit.get('reason') not in {'', None, 'phase_scales'}
    ), f'The failed phase attempt needs a failed chat and report row: {fit}, {card}'


def seed_recent_project(actor, folder, original):
    replacement = beer_project(folder)
    cell = replacement / 'structures/ferrite.edi'
    cell.write_text(cell.read_text().replace('_cell.length_a 2.886', '_cell.length_a 2.864'))
    assert actor.command('open', path=str(replacement))['reply']['opened'], (
        'Load the distinct fixture before the test to record its state and seed Recent Projects'
    )
    actor.until(lambda row: not row['ui']['project']['calculating'])
    baseline = native.qml(actor, 'testAppObjects.fitValues()')
    assert baseline.get(CELL) == 2.864, 'The replacement has a different value on the same path'
    assert actor.command('open', path=str(original))['reply']['opened'], (
        'Return to the original project before arming the tests of manual interruption'
    )
    actor.until(lambda row: not row['ui']['project']['calculating'])
    return replacement, baseline


def real_recent_control(actor, replacement):
    actor.command('click', name='appBar.tab.project')
    if native.qml(actor, 'window.assistantPanelShown'):
        actor.command('click', name='assistant.toggle')
    shown.await_playback(actor, lambda host: native.qml(host, '!window.assistantPanelShown'))
    index = native.qml(actor, f'RecentProjects.rowOf({json.dumps(str(replacement))})')
    assert index >= 0, 'The replacement has its own row in the real Recent Projects list'
    name = f'recentProjects.path.{index}'

    def reachable(host):
        return native._unique_input_control(host.command('inspect'), name)

    if not reachable(actor):
        group_name = 'group.recentProjects'
        group = native.control_expression(group_name)
        title = 'test.phase.recentProjectsTitle'
        assert native.qml(
            actor,
            f'(() => {{ const title = ({group})?.titleArea; if (!title) return false; '
            f'title.objectName = {json.dumps(title)}; return true; }})()',
        ), 'Identify the original Recent Projects title button for a real press'
        actor.command('click', name=title)
    shown.await_playback(actor, reachable, seconds=10)
    return name


def press_at_phase_boundary(actor, name, boundary):
    worker = boundary == 'worker'
    condition = (
        'Session.project.fit.running && testAppObjects.solverHeld()'
        if worker
        else 'watch.published'
    )
    guard = (
        'JSON.stringify((() => { '
        'const watch = testAppObjects.snapshot().find('
        'o => o.objectName === "shownFitValuesObserver");'
        f' if (!watch || !Session.project || !({condition})'
        ' || watch.log.some(e => e.kind === "undo")) return null;'
        ' return {running: Session.project.fit.running, published: watch.published,'
        ' chat: testAppObjects.shownFitChat()}; })())'
    )
    actor.command('arm_guarded_input', action='click', name=name, guard=guard)
    if not worker:
        native.qml(actor, '(testAppObjects.releaseSolver(), true)')

    def delivered(host):
        result = host.command('guarded_input_receipt', keep_armed=True)['reply']
        assert not result.get('error'), (
            f'The original {name} must receive its real press: {result}'
        )
        return result if result.get('delivered') else None

    receipt = shown.await_playback(actor, delivered, seconds=25)
    actor.command('guarded_input_receipt')
    assert receipt['before']['running'] is worker, (
        'The real control must receive input on the authored side of phase result publication'
    )
    if not worker:
        assert receipt['before']['published'], (
            'The original phase result must already be published'
        )
    return receipt['before']['chat']


def answer_project_prompt(actor, replacement):
    def choice(host):
        ready = native.qml(
            host,
            """(() => {
            const names = ['unsavedChanges.discard', 'unsavedChanges.close'];
            return names.find(name => testAppObjects.snapshot().some(o =>
                o.objectName === name && o.visible && o.enabled)) || null;
        })()""",
        )
        if ready:
            return ready
        project = host.command('inspect')['ui']['project']
        if replacement is None and not project.get('path'):
            return 'closed'
        if replacement is not None and project.get('path') == str(replacement):
            return 'opened'
        return None

    answer = shown.await_playback(actor, choice, seconds=20)
    if answer.startswith('unsavedChanges.'):
        actor.command('click', name=answer)


@pytest.mark.parametrize('boundary', ['worker', 'published'])
@pytest.mark.parametrize('interrupt', ['stop', 'close', 'open'])
def test_phase_interruption_cannot_publish_or_move_its_result(
    tmp_path, app_source, boundary, interrupt
):
    project = beer_project(tmp_path)
    with shown.shown_fit(tmp_path, project, None) as actor:
        replacement, baseline = (
            seed_recent_project(actor, tmp_path / 'replacement', project)
            if interrupt == 'open'
            else (None, None)
        )
        opening = prepare(actor, app_source, phase_givens(), mode='hold')
        try:
            reach_phase_boundary(actor, 'testAppObjects.solverHeld()')
            if interrupt == 'open':
                control = real_recent_control(actor, replacement)
            else:
                control = (
                    'assistant.stopVisibleAction' if interrupt == 'stop' else 'appBar.button.reset'
                )
            before_chat = press_at_phase_boundary(actor, control, boundary)
            if interrupt != 'stop':
                answer_project_prompt(actor, replacement)
        finally:
            native.qml(actor, '(testAppObjects.releaseSolver(), true)')
        shown.await_playback(actor, lambda a: a.command('messages_probe')['ui']['state'] == 'idle')
        shown.await_playback(actor, lambda a: native.qml(a, '!testAppObjects.solverActive()'))
        actor.until(lambda row: not row['ui']['project'].get('calculating', False))
        trace = values.read_trace(actor)
        outcome = shown.playback_reply(actor)
        after_chat = native.qml(actor, CHAT)
        (tmp_path / 'phase-interruption.json').write_text(
            json.dumps({
                'trace': trace,
                'before_chat': before_chat,
                'after_chat': after_chat,
                'outcome': outcome,
            }),
            encoding='utf-8',
        )
        assert phase_press(trace) is not None and not any(
            row['kind'] == 'undo' for row in trace
        ), 'Interrupt the actual phase attempt before an Undo can deliver'
        assert not any(
            row.get('status') in {'accepted', 'reduced', 'completed', 'plateau'}
            for row in texts(before_chat + after_chat)
        ), 'The interrupted phase Fit must not leave a successful chat step'
        assert not (outcome and outcome['value'].get('adopted')), (
            'The interrupted phase Fit must not report adopted values'
        )
        assert not (
            outcome
            and shown.fit_report(outcome['value']).get('status') in {'completed', 'plateau'}
        ), 'The interrupted phase Fit must not publish a completed report'
        expected = baseline if interrupt == 'open' else {} if interrupt == 'close' else opening
        if interrupt == 'open':
            assert actor.command('inspect')['ui']['project']['path'] == str(replacement), (
                'The real Recent Projects row must open the authored replacement project'
            )
        assert native.qml(actor, 'testAppObjects.fitValues()') == expected, (
            'An interrupted phase Fit must preserve the project receiving the user action'
        )


def test_joint_phase_fit_has_one_click_text_and_report_row_per_solver_attempt(
    tmp_path, app_source
):
    project = beer_project(tmp_path)
    with shown.shown_fit(tmp_path, project, None) as actor:
        prepare(actor, app_source, phase_givens(), banks=BANKS)
        trace, solvers, chat, report = finish(actor, tmp_path)
    assert phase_press(trace) is not None and set(report.get('scope', [])) == set(BANKS), (
        'The joint example must run the shown phase screen on the two original measured banks'
    )
    attempts = assert_measured_fit_count(trace, solvers, chat, report)
    assert any(set(solvers[i]['datasets']) == set(BANKS) for i in attempts), (
        'The joint fixture must send both original measured banks to a real solver attempt'
    )


@pytest.mark.parametrize('case', ['nuclear-only', 'magnetic-only'])
def test_one_enabled_phase_needs_no_phase_screen(tmp_path, app_source, case):
    if case == 'nuclear-only':
        project = values.unchecked_project(tmp_path, 'pd-neut-cwl_lbco-hrpt')
        wanted = ['experiment.linked_structures[lbco].scale']
    else:
        project = values.unchecked_project(tmp_path, 'pd-neut-cwl_ceb6-d20')
        # This published pattern enables the magnetic structure and disables its nuclear parent.
        wanted = ['structures[ceb6_55_360].iso_magneticmode[1].value']
    with shown.shown_fit(tmp_path, project, None) as actor:
        opening = prepare(actor, app_source, {'subset': wanted})
        trace, solvers, _, _ = finish(actor, tmp_path)
    assert all(path in opening for path in wanted), (
        'The native project has the authored phase term'
    )
    assert phase_press(trace) is None, (
        'One enabled nuclear or magnetic phase needs no phase screen'
    )
    assert delivered_fits(trace) and any(call['descent'] for call in solvers), (
        'The original selected fit must still reach a solver through its own Fit button'
    )
