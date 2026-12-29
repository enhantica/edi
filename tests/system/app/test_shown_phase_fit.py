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


def phase_watch(mode='', interrupt=''):
    script = values.WATCH.replace(
        'property var log }',
        'property var log; property bool phase; property bool result; property bool interrupted }',
    ).replace(
        "property bool interrupted }', fit);",
        "property bool interrupted }', window.contentItem);",
    )
    return script.replace(
        '    fit.clicked.connect',
        f'    const mode = {json.dumps(mode)};\n'
        f'    const interrupt = {json.dumps(interrupt)};\n'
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
        if (!interrupt || !watch.result || watch.interrupted) return;
        watch.interrupted = true;
        Qt.callLater(() => {
            if (interrupt === 'stop') {
                const stop = named('assistant.stopVisibleAction');
                snapshot('phase-interrupt', {delivered: !!stop && stop.visible && stop.enabled});
                if (stop && stop.visible && stop.enabled) stop.clicked();
            } else {
                snapshot('phase-interrupt', {delivered: true});
                Session.closeProject();
            }
        });
    });
    fit.clicked.connect""",
    )


def prepare(actor, stamp, givens, *, banks=(), mode='', interrupt=''):
    values.verify_app_source(actor, stamp)
    arguments = {'givens': givens}
    if banks:
        arguments['scope'] = {'experiments': list(banks)}
    actor.configure_turns([[native.tool_call('run_fit_sequence', 'visible-fit', **arguments)]])
    assert native.qml(actor, phase_watch(mode, interrupt)), (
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
    assert len(delivered_fits(trace)) == len(real) > 0, (
        'The selected cell fit must reach its own scientific solve through the real Fit button'
    )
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


@pytest.mark.parametrize('boundary', ['worker', 'published'])
@pytest.mark.parametrize('interrupt', ['stop', 'replace'])
def test_phase_interruption_cannot_publish_or_move_its_result(
    tmp_path, app_source, boundary, interrupt
):
    project = beer_project(tmp_path)
    with shown.shown_fit(tmp_path, project, None) as actor:
        if interrupt == 'replace':
            replacement_dir = tmp_path / 'replacement'
            replacement_dir.mkdir()
            replacement = beer_project(replacement_dir)
            cell = replacement / 'structures/ferrite.edi'
            cell.write_text(
                cell.read_text().replace('_cell.length_a 2.886', '_cell.length_a 2.864')
            )
            for path in (replacement, project):
                assert actor.command('open', path=str(path))['reply']['opened'], (
                    'Open each independent project before arming the phase fit'
                )
                actor.until(lambda row: not row['ui']['project']['calculating'])
                if path == replacement:
                    baseline = native.qml(actor, 'testAppObjects.fitValues()')
            assert baseline.get(CELL) == 2.864, (
                'The replacement must have a different authored value on the same parameter path'
            )
        opening = prepare(
            actor,
            app_source,
            phase_givens(),
            mode='hold' if boundary == 'worker' else '',
            interrupt=interrupt if boundary == 'published' else '',
        )
        if boundary == 'worker':
            try:
                reach_phase_boundary(actor, 'testAppObjects.solverHeld()')
                assert native.qml(actor, 'Session.project.fit.running'), (
                    'The original phase Fit must be running when the user interrupts it'
                )
                if interrupt == 'stop':
                    actor.command('click', name='assistant.stopVisibleAction')
                else:
                    actor.command('close_project')
            finally:
                native.qml(actor, '(testAppObjects.releaseSolver(), true)')
        else:
            reach_phase_boundary(
                actor, f'{values.LOG}.some(e => e.kind === "phase-interrupt" && e.delivered)'
            )
        if interrupt == 'replace':
            assert actor.command('open', path=str(replacement))['reply']['opened'], (
                'The replacement project must open through the real desktop session'
            )
            actor.until(lambda row: not row['ui']['project']['calculating'])
        shown.await_playback(actor, lambda a: a.command('messages_probe')['ui']['state'] == 'idle')
        shown.await_playback(actor, lambda a: native.qml(a, '!testAppObjects.solverActive()'))
        actor.until(lambda row: not row['ui']['project']['calculating'])
        trace = values.read_trace(actor)
        outcome = shown.playback_reply(actor)
        assert phase_press(trace) is not None and not any(
            row['kind'] == 'undo' for row in trace
        ), 'Interrupt the actual phase attempt before an Undo can deliver'
        assert not any(
            row.get('status') in {'accepted', 'completed'}
            for row in texts(native.qml(actor, CHAT))
        ), 'The interrupted phase Fit must not leave a successful chat step'
        assert not (outcome and outcome['value'].get('adopted')), (
            'The interrupted phase Fit must not report adopted values'
        )
        assert not (
            outcome
            and shown.fit_report(outcome['value']).get('status') in {'completed', 'plateau'}
        ), 'The interrupted phase Fit must not publish a completed report'
        expected = baseline if interrupt == 'replace' else opening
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
def test_single_nuclear_phase_needs_no_phase_screen(tmp_path, app_source, case):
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
