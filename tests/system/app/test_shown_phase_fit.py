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
BEER_SCALES = (
    'experiments[expt_n2].linked_structures[ferrite].scale',
    'experiments[expt_n2].linked_structures[austenite].scale',
    'experiments[expt_s2].linked_structures[ferrite].scale',
    'experiments[expt_s2].linked_structures[austenite].scale',
)
BEER_GROUP = 'profile.cell'
BEER_GROUP_TITLE = 'Step 1: Scale, peak broadening σ₁²'
CELL = 'structures[ferrite].cell.length_a'
TERMINAL_BANK = 'heidi_55k'
TERMINAL_SCALE = 'experiments[heidi_55k].linked_structures[cosio_55k].scale'
TERMINAL_SITE = 'structures[cosio_55k].atom_sites[Co2].fract_x'
TERMINAL_EDITS = (TERMINAL_SCALE, TERMINAL_SITE)
SOLVERS = 'testAppObjects.solverCalls()'
CHAT = 'testAppObjects.shownFitChat()'
FIT = values.FIT
PROJECT_RELEASED = (
    '!Session.project.undoBlocked && !Session.project.calculating && '
    '!Session.project.fit.running && !Session.assistant.canCancel && '
    '!testAppObjects.solverActive()'
)


app_source = values.expected_app_source


def joint_givens():
    return {
        'subset': [
            *BEER_SCALES,
            *(
                f'experiments[{bank}].instrument_profile.broad_gauss_sigma_{term}'
                for bank in BANKS
                for term in (0, 1, 2)
            ),
        ]
    }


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
            *BEER_SCALES,
        ]
    }


def phase_watch(mode=''):
    script = values.WATCH.replace(
        'property var log }',
        'property var log; property var record; property var openedFields; property bool phase; '
        'property bool result; property bool published }',
    ).replace(
        "property bool interrupted }', fit);",
        "property bool interrupted }', window.contentItem);",
    )
    return script.replace(
        '    fit.clicked.connect',
        f'    const mode = {json.dumps(mode)};\n'
        f'    const terminalScale = {json.dumps(TERMINAL_SCALE)};\n'
        '    watch.openedFields = openedFields;\n'
        f"    watch.record = () => snapshot('settled', {{"
        f'solverCount: testAppObjects.solverCalls().length, '
        f'projectReleased: Session.project === project && ({PROJECT_RELEASED})}});\n'
        """
    const arm = () => {
        if (pressed !== fit.objectName || watch.phase) return;
        const input = testAppObjects.pendingFit();
        if (!input || input.kind !== 'scales')
            return;
        const terminal = mode === 'terminal-refusal';
        if (terminal && (input.stage !== 'first_fit' || input.part !== 2
                || !input.free.includes(terminalScale)))
            return;
        watch.phase = true;
        const eligible = input.free.some(path => path.endsWith('.scale'));
        const fault = terminal ? 'refusal' : mode;
        const armed = eligible && (!fault || testAppObjects.nextSolverControl(fault));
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


def settled_trace(actor):
    native.qml(actor, f'({values.LOG.removesuffix(".log")}.record(), true)')
    return values.read_trace(actor)


def finish(actor, folder, *, wait_for_release=False):
    outcome = shown.settle(actor)
    shown.await_playback(
        actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle'
    )
    if wait_for_release:
        shown.await_playback(actor, lambda host: native.qml(host, PROJECT_RELEASED))
    trace = settled_trace(actor)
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


def table_steps(chat):
    return [
        line[2:-2].split(' | ')
        for card in chat
        if card['type'] == 'fitSequenceReport'
        for line in card['report_tables'].splitlines()
        if re.match(r'^\| Step \d+:', line)
    ]


def fit_heading(trace, start, stop, bank='joint'):
    result = next((row for row in trace[start:stop] if row['kind'] == 'fit-result'), None)
    assert result is not None, 'The actual Fit must publish its own status-bar caption'
    return result['caption'].rsplit(' · ', 1)[0].removesuffix(f' · {bank}')


def assert_opening_pair(trace, presses, chat):
    scale, group = presses[:2]
    fourth_boundary = presses[2]
    assert (
        trace[scale]['input']['stage'] == trace[group]['input']['stage'] == BEER_GROUP
        and trace[scale]['input']['kind'] == 'scales'
        and trace[group]['input']['kind'] == 'first'
        and phase_press(trace) == scale + 1
    ), 'The first two Beer clicks must be the authored scale Fit and its group Fit'
    headings = [f'{BEER_GROUP_TITLE} · scales first', BEER_GROUP_TITLE]
    assert [
        fit_heading(trace, scale, group),
        fit_heading(trace, group, fourth_boundary),
    ] == headings, 'The two original Fit captions must share Step 1 with distinct headings'
    actual = table_steps(chat)
    assert [row[0] for row in actual[:2]] == headings, (
        'The visible table must distinguish the authored opening scale and group Fits'
    )


def delivered_undo(trace, start, stop, expected):
    delivered = [
        i for i in range(start, stop) if trace[i]['kind'] == 'undo' and trace[i]['pointer']
    ]
    assert len(delivered) == 1, 'The observed Fit must have one delivered Undo of its own'
    undo = trace[delivered[0]]
    differences = values.changed(expected['values'], undo['values'])
    assert not differences and undo['free'] == expected['free'], (
        f'The delivered Undo must publish the exact Fit checkpoint. Changed values '
        f'{sorted(differences)}, expected Free {expected["free"]}, observed Free {undo["free"]}'
    )
    return delivered[0]


def assert_scale_transfer(trace, scale, group, solvers, attempts):
    undo = delivered_undo(trace, scale + 1, group, trace[scale])
    measured = solvers[attempts[0]]['result']
    following = solvers[attempts[1]]
    writes = values.transitions(trace[undo : group + 1])
    scales = set(BEER_SCALES)
    edits = [(undo + i, changed & scales) for i, changed in writes.items() if changed & scales]
    assert len(edits) == 1 and edits[0][0] < group and edits[0][1] == scales, (
        'Between Undo and the group Fit one edit must write all four authored scales'
    )
    edit = edits[0][0]
    prior_fields = next(row['fields'] for row in reversed(trace[undo:edit]) if 'fields' in row)
    assert values.shown_step_writes(trace, edit, group, scales, prior_fields) == scales, (
        'The grouped edit must use its first editor and show all four scales before the next Fit'
    )
    for path in BEER_SCALES:
        number = measured[path]
        assert (
            trace[edit]['values'][path] == number
            and trace[group]['values'][path] == number
            and following['values'][path] == number
            and following['provider'][path] == number
        ), f'{path} must carry the measured phase result through the editor to the next solver'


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
    actor.connect()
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
    receipt = guarded_press_receipt(actor, name)
    assert receipt['running'] is worker, (
        'The real control must receive input on the authored side of phase result publication'
    )
    if not worker:
        assert receipt['published'], 'The original phase result must already be published'
    return receipt['chat']


def guarded_press_receipt(actor, name, *, seconds=25):
    def delivered(host):
        result = host.command('guarded_input_receipt', keep_armed=True)['reply']
        assert not result.get('error'), (
            f'The original {name} must receive its real press: {result}'
        )
        return result if result.get('delivered') else None

    receipt = shown.await_playback(actor, delivered, seconds=seconds)
    actor.command('guarded_input_receipt')
    return receipt['before']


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
    tmp_path, app_source, boundary, interrupt, monkeypatch
):
    if interrupt == 'open':
        # Recent Projects excludes the app's temporary tree.
        app_temporary = tmp_path / 'app-temp'
        app_temporary.mkdir()
        monkeypatch.setenv('TMPDIR', str(app_temporary))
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
    project = values.unchecked_project(tmp_path, BEER)
    with shown.shown_fit(tmp_path, project, None) as actor:
        selected = set(joint_givens()['subset'])
        paths = native.qml(actor, 'testAppObjects.fitParameterPaths()')
        assert selected <= set(paths), 'The native project exposes every authored scale and width'
        # With nothing ticked, hold the complement so the selected terms go through their groups.
        prepare(actor, app_source, {'fixed': sorted(set(paths) - selected)})
        trace, solvers, chat, report = finish(actor, tmp_path)
    reported_banks = {row['name'] for row in report.get('banks', [])}
    assert phase_press(trace) is not None and reported_banks == set(BANKS), (
        'The joint example must run the shown phase screen and report both original measured banks'
    )
    attempts = assert_measured_fit_count(trace, solvers, chat, report)
    presses = [i for i, row in enumerate(trace) if row.get('control') == FIT]
    assert len(presses) >= 3, (
        'The canonical Beer sequence must include the opening pair and groups'
    )
    assert_opening_pair(trace, presses, chat)
    assert_scale_transfer(trace, presses[0], presses[1], solvers, attempts)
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


def test_finished_scale_fit_keeps_its_rows_when_stop_interrupts_scale_edits(tmp_path, app_source):
    project = values.unchecked_project(tmp_path, BEER)
    givens = joint_givens()
    with shown.shown_fit(tmp_path, project, None) as actor:
        prepare(actor, app_source, givens, banks=BANKS, mode='hold')
        reach_phase_boundary(actor, 'testAppObjects.solverHeld()')
        guard = f"""JSON.stringify((() => {{
            const scales = {json.dumps(BEER_SCALES)};
            const watch = testAppObjects.snapshot().find(
                o => o.objectName === 'shownFitValuesObserver');
            if (!watch?.published || !Session.assistant.canCancel) return null;
            const phase = watch.log.findIndex(e => e.kind === 'phase-armed');
            const press = watch.log[phase - 1];
            if (!press || press.control !== '{FIT}') return null;
            const fitPresses = watch.log.filter(e => e.control === '{FIT}');
            const fitClicks = watch.log.filter(e => e.kind === 'fit');
            if (fitPresses.length !== 1 || fitClicks.length !== 1 || !fitClicks[0].pointer)
                return null;
            const result = testAppObjects.solverCalls()[press.solverCount];
            if (!result?.descent || result.fault) return null;
            const undo = watch.log.findIndex(
                (e, i) => i > phase && e.kind === 'undo' && e.pointer);
            if (undo < 0) return null;
            const afterUndo = watch.log.slice(undo + 1);
            const now = testAppObjects.fitValues();
            const written = scales.filter(path => Number.isFinite(press.values[path])
                && Number.isFinite(result.result[path])
                && press.values[path] !== result.result[path]
                && now[path] === result.result[path]);
            if (written.length !== scales.length) return null;
            const fields = watch.openedFields();
            if (fields.length !== 1) return null;
            const first = fields[0];
            if (!written.includes(first.path) || !Number.isFinite(first.number) ||
                Math.abs(first.number - now[first.path]) >
                    1e-10 * Math.max(1, Math.abs(first.number))) return null;
            for (const entry of afterUndo) {{
                for (const field of entry.fields ?? []) {{
                    if (field.path !== first.path || field.editor !== first.editor) return null;
                }}
            }}
            return {{written, shown: [first.path], projectHeld: !!Session.project.undoBlocked}};
        }})())"""
        name = 'assistant.stopVisibleAction'
        try:
            actor.command('arm_guarded_input', action='click', name=name, guard=guard)
        finally:
            native.qml(actor, '(testAppObjects.releaseSolver(), true)')
        try:
            receipt = guarded_press_receipt(actor, name, seconds=240)
        except AssertionError:
            (tmp_path / 'phase-stop-unreached.json').write_text(
                json.dumps({
                    'trace': values.read_trace(actor),
                    'solvers': native.qml(actor, SOLVERS),
                }),
                encoding='utf-8',
            )
            raise
        shown.await_playback(actor, shown.stop_has_settled)
        shown.await_playback(
            actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle'
        )
        shown.await_playback(actor, lambda host: native.qml(host, PROJECT_RELEASED))
        trace = settled_trace(actor)
        outcome = shown.playback_reply(actor)
        chat = native.qml(actor, CHAT)
        solvers = native.qml(actor, SOLVERS)
        (tmp_path / 'phase-stop-between-edits.json').write_text(
            json.dumps({
                'trace': trace,
                'receipt': receipt,
                'chat': chat,
                'outcome': outcome,
                'solvers': solvers,
            }),
            encoding='utf-8',
        )
    assert_stopped_phase_fit(trace, solvers, chat, receipt)


def assert_stopped_phase_fit(trace, solvers, chat, receipt):
    phase = phase_press(trace)
    assert phase is not None, 'The stopped request must contain the delivered phase Fit'
    heading = fit_heading(trace, phase, len(trace))
    assert (
        set(receipt['written']) == set(BEER_SCALES)
        and len(receipt['shown']) == 1
        and receipt['shown'][0] in receipt['written']
    ), 'Stop must land after all four scale writes with only the first editor shown'
    assert (
        [i for i, row in enumerate(trace) if row.get('control') == FIT] == [phase - 1]
        and len(delivered_fits(trace)) == 1
        and trace[phase - 1]['input']['kind'] == 'scales'
        and trace[phase - 1]['solverCount'] == 0
        and len(solvers) == trace[-1]['solverCount'] == 1
    ), 'Only the one clicked scale solver may run up to project release after Stop'
    assert receipt['projectHeld'] and trace[-1]['projectReleased'], (
        'The stopped sequence must release the same project it held at the Stop press'
    )
    measured = solvers[0]
    assert measured['descent'] and measured['chi_square'] is not None, (
        'The observed scale Fit must carry a measured trial chi-square'
    )
    captions = [row['caption'].partition(' · χ² ') for row in texts(chat)]
    table = table_steps(chat)
    chat_headings = [title for title, _, _ in captions]
    report_headings = [row[0] for row in table]
    assert chat_headings == report_headings == [heading], (
        'The finished scale Fit keeps its observed caption in its own chat and visible report rows'
    )
    score = f'{measured["chi_square"]:.2f}'
    rwp = f'{100 * measured["rwp"]:.2f}'
    row = table[0]
    assert (
        any(
            card['type'] == 'fitSequenceReport'
            and card['report_tables'].startswith('Auto fit was stopped before its end.\n')
            and table_steps([card]) == table
            for card in chat
        )
        and captions[0][2].partition(' (')[2].startswith('rejected:')
        and row[-1].startswith('rejected:')
        and re.fullmatch(r'0 of \d+', row[1])
    ), 'The chat and report must show a discarded scale trial in a stopped Auto fit'
    assert (
        re.findall(r'\d+\.\d+', captions[0][2].partition(' (')[0])[-1:] == [score]
        and re.findall(r'\d+\.\d+', row[2])[-1:] == [score]
        and re.findall(r'\d+\.\d+', row[3]) == [rwp]
        and row[4] == str(measured['iterations'])
    ), 'The chat and report must carry the measured χ², with Rwp and iterations in the report'
    assert (
        trace[-1]['kind'] == 'settled'
        and trace[-1]['values'] == trace[0]['values']
        and trace[-1]['free'] == trace[0]['free']
    ), 'After Stop settles, every opening value and Free box must be restored'


def test_returned_phase_refusal_never_shows_trial_values_or_agreement(tmp_path, app_source):
    with shown.shown_fit(tmp_path, beer_project(tmp_path), None) as actor:
        prepare(actor, app_source, phase_givens(), banks=BANKS, mode='returned-refusal')
        trace, solvers, chat, report = finish(actor, tmp_path)
    marked = phase_press(trace)
    assert marked is not None and trace[marked]['armed'], (
        'The returned refusal must be armed on the original delivered scale Fit'
    )
    press = trace[marked - 1]
    assert press.get('control') == FIT, 'Read the authored phase trial from its own Fit press'
    call = solvers[press['solverCount']]
    moved = {
        path
        for path in press['input']['free']
        if call['result'].get(path) != press['values'][path]
    }
    assert (
        call['fault'] == 'returned-refusal'
        and all(call[key] is not None for key in ('chi_square', 'rwp', 'wss'))
        and moved
    ), 'The refused engine status must carry its own finite figures and changed trial values'
    attempts = assert_measured_fit_count(trace, solvers, chat, report)
    ordinal = attempts.index(press['solverCount'])
    fit = report['fits'][ordinal]
    caption = texts(chat)[ordinal]['caption']
    boundary = next(
        (
            i
            for i, row in enumerate(trace[marked:], marked)
            if row['kind'] == 'undo' and row['pointer']
        ),
        None,
    )
    assert boundary is not None, 'The returned refusal must have its own delivered Undo'
    published = {
        path
        for path in moved
        for row in trace[marked:boundary]
        if row['values'][path] != press['values'][path]
    }
    assert_refusal_row(trace, marked, boundary, chat, fit, ordinal)
    assert ordinal + 1 < len(attempts), 'The refused phase Fit must be followed by a real solver'
    next_press = next(i for i in range(boundary + 1, len(trace)) if trace[i].get('control') == FIT)
    assert_refused_scale_checkpoint(
        trace, press, marked, next_press, solvers[attempts[ordinal + 1]], moved
    )
    assert (
        not published
        and fit.get('chi_square') is None
        and fit.get('rwp') is None
        and 'χ²' not in caption
        and not any(re.search(r'\d', cell) for cell in table_steps(chat)[ordinal][2:4])
    ), (
        'A refused returned status must show neither its trial values nor its agreement. '
        f'Changed fields {sorted(published)}, report row {fit}, chat {caption}'
    )


def assert_refused_scale_checkpoint(trace, press, start, next_press, solver, scales):
    undo = delivered_undo(trace, start, next_press, press)
    assert all(
        row['values'].get(path) == press['values'][path]
        for row in trace[undo : next_press + 1]
        for path in scales
    ), 'The live project must not take any refused scale after Undo or at the next Fit'
    assert all(
        solver['values'].get(path) == press['values'][path]
        and solver['provider'].get(path) == press['values'][path]
        for path in scales
    ), 'The next actual solver must start with the pre-refusal scales'


def assert_refusal_row(trace, start, stop, chat, fit, ordinal, bank='joint'):
    title = fit_heading(trace, start, stop, bank=bank)
    cards = texts(chat)
    rows = table_steps(chat)
    assert ordinal < len(cards) and ordinal < len(rows), (
        'The delivered refused Fit must have its own chat and visible report entries'
    )
    caption = cards[ordinal]['caption']
    row = rows[ordinal]
    assert (
        fit['kind'] == 'scales'
        and fit['stage'] == trace[start - 1]['input']['stage']
        and fit['reason'].startswith('engine_refusal')
        and caption.partition(' (')[0].partition(' · χ² ')[0] == title
        and 'the fit could not run' in caption
        and row[0] == title
        and 'the fit could not run' in row[-1]
    ), f'The refusal must be attached to its own scale Fit: {title}'
    assert (
        re.match(r'(?:rejected|refused|undone):', caption.rpartition(' (')[2])
        and re.match(r'(?:rejected|refused|undone):', row[-1])
        and (row[1] == '—' or re.fullmatch(r'0 of \d+', row[1]))
    ), 'The visible scale Fit must be refused or undone with no kept terms'


def test_terminal_scale_refusal_undo_restores_the_actual_click(tmp_path, app_source):
    project = values.unchecked_project(tmp_path, 'sc-neut-cwl_cosio-heidi')
    with shown.shown_fit(tmp_path, project, None) as actor:
        prepare(actor, app_source, {'subset': TERMINAL_EDITS}, mode='terminal-refusal')
        trace, solvers, chat, report = finish(actor, tmp_path, wait_for_release=True)
    marked = phase_press(trace)
    assert marked is not None and trace[marked]['armed'], (
        f'Reach the independent second-attempt scale Fit on {TERMINAL_BANK}'
    )
    press = trace[marked - 1]
    assert (
        press.get('control') == FIT
        and press['input']['part'] == 2
        and TERMINAL_SCALE in press['input']['free']
        and solvers[press['solverCount']]['fault'] == 'refusal'
    ), 'The engine must refuse the authored independent scale Fit after its delivered click'
    presses = assert_terminal_fit_inventory(trace, solvers, chat, report)
    assert len(presses) == 3 and presses[-1] == marked - 1, (
        'The third HEiDi Fit must be the refused scale Fit after the first group result'
    )
    kept_fit, refused_fit = presses[1:]
    kept_caption = [
        row['caption'] for row in trace[kept_fit:refused_fit] if row['kind'] == 'fit-result'
    ]
    kept = values.fit_publication(trace, solvers, kept_fit, refused_fit)
    assert (
        kept is not None and len(kept_caption) == 1 and kept_caption[0].endswith(' · accepted')
    ), 'The second HEiDi Fit must publish the measured kept result on screen'
    assert_refusal_row(
        trace,
        marked,
        len(trace),
        chat,
        report['fits'][2],
        2,
        bank=TERMINAL_BANK,
    )
    assert_terminal_undo(trace, marked, press, kept)


def assert_terminal_fit_inventory(trace, solvers, chat, report):
    presses = [i for i, row in enumerate(trace) if row.get('control') == FIT]
    assert (
        len(presses) == len(solvers) == trace[-1]['solverCount'] == 3
        and trace[-1]['projectReleased']
        and [trace[i]['solverCount'] for i in presses] == [0, 1, 2]
    ), 'Exactly the three clicked solvers may run through terminal project release'
    assert_measured_fit_count(trace, solvers, chat, report)
    headings = []
    for ordinal, (start, stop) in enumerate(pairwise([*presses, len(trace)])):
        clicks = [i for i in delivered_fits(trace) if start < i < stop]
        results = [row['solverCount'] for row in trace[start:stop] if row['kind'] == 'fit-result']
        fit = report['fits'][ordinal]
        assert (
            len(clicks) == 1
            and results == [ordinal + 1]
            and fit['stage'] == trace[start]['input']['stage']
            and fit['iterations'] == solvers[ordinal]['iterations']
        ), f'Terminal Fit {ordinal + 1} must own its delivered click, solver result and report row'
        headings.append(fit_heading(trace, start, stop, bank=TERMINAL_BANK))
    assert (
        [row['caption'].partition(' (')[0].partition(' · χ² ')[0] for row in texts(chat)]
        == [row[0] for row in table_steps(chat)]
        == headings
    ), 'The three delivered terminal-case Fits must have their own ordered chat and report titles'
    return presses


def assert_terminal_undo(trace, marked, press, kept):
    undo = delivered_undo(trace, marked, len(trace), press)
    restored = trace[undo:]
    free = [set(row['free']) for row in restored if 'free' in row]
    clicks = [row for row in restored if row['kind'] == 'free-click']
    assert (
        len(clicks) == 1
        and clicks[0]['path'] == TERMINAL_SITE
        and re.fullmatch(r'parameters\.free\.\d+', clicks[0]['control'])
        and clicks[0]['before'] is False
        and clicks[0]['after'] is True
        and [after for before, after in pairwise(free) if after != before]
        == [set(press['free']) | {TERMINAL_SITE}]
    ), 'After Undo, only the delivered Co2 x Free click may restore its selection'
    remaining = set(TERMINAL_EDITS)
    assert values.changed(press['values'], kept) == remaining, (
        'Only the authored scale and site may differ between the kept result and terminal click'
    )
    before = []
    for relative, paths in values.transitions(restored).items():
        edit = undo + relative
        row = trace[edit]
        for path in sorted(paths):
            assert path in remaining and row['values'].get(path) == kept[path], (
                f'Only authored values may change to the kept result after the terminal Undo. '
                f'Unexpected write to {path}: {row["values"].get(path)}'
            )
        assert values.shown_step_writes(trace, edit, len(trace) - 1, paths, before) == paths, (
            'The kept numbers must be written through the first editor '
            'and each shown before release'
        )
        remaining -= paths
        before = row.get('fields', before)
    assert not remaining and trace[-1]['kind'] == 'settled' and trace[-1]['values'] == kept, (
        f'The terminal refusal must settle to the exact kept result after its shown edits. '
        f'Missing edits {sorted(remaining)}'
    )
