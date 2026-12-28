"""Witness the header and individual Free-box clicks of a shown Auto fit."""

import json
import shutil

import pytest

from tests.system.app import test_visible_staged_fit as shown
from tests.system.py import test_e11_t5_dev_native_integration as native

BOXES = tuple(f'experiment.background[{n}].intensity' for n in range(1, 9))
FREE_MOST = BOXES[:6]
KEEP_FIXED = BOXES[6:]

WATCH = r"""
(function (stopAfterClearing) {
    const project = Session.project;
    const table = project.parameters;
    const assistant = Session.assistant;
    const named = name => testAppObjects.snapshot().find(o => o.objectName === name);
    const fit = named('statusBar.fit.button');
    const undo = named('appBar.button.undo');
    if (!fit || !undo)
        return false;
    const watch = Qt.createQmlObject('import QtQml; QtObject { property var log }', fit);
    watch.objectName = 'freeBoxesObserver';
    const log = {actions: [], firstFit: null, stop: null, undo: 0, freedFixed: []};
    watch.log = log;

    function freePaths() {
        const free = [];
        for (let row = 0; row < table.count; ++row) {
            const item = table.item(row, 'parameter');
            if (item.free)
                free.push(item.path);
        }
        return free.sort();
    }
    for (let row = 0; row < table.count; ++row) {
        const item = table.item(row, 'parameter');
        if (item.path.startsWith('experiment.background[') && !item.free)
            item.freeChanged.connect(() => {
                if (!log.firstFit && item.free)
                    log.freedFixed.push(item.path);
            });
    }

    let position = null;
    let disconnect = null;
    function hit(control) {
        if (!control || !control.visible || !control.enabled || !position)
            return false;
        const p = control.mapFromItem(null, position.x, position.y);
        return p.x >= 0 && p.x < control.width && p.y >= 0 && p.y < control.height;
    }
    function watchClick(control, action, path = '') {
        function release() {
            control.clicked.disconnect(record);
            disconnect = null;
        }
        function record() {
            release();
            log.actions.push({action, path, free: freePaths()});
            if (!stopAfterClearing || action !== 'box'
                    || !log.actions.some(e => e.action === 'free'))
                return;
            Qt.callLater(() => {
                const stop = named('assistant.stopVisibleAction');
                if (!log.stop && stop && stop.visible && stop.enabled) {
                    log.stop = {free: freePaths(), after: log.actions.length};
                    stop.clicked();
                }
            });
        }
        control.clicked.connect(record);
        disconnect = release;
    }

    assistant.actionPointerMoved.connect(point => { position = point; });
    assistant.actionPointerHidden.connect(() => { position = null; });
    assistant.actionPointerPressed.connect(() => {
        if (disconnect)
            disconnect();
        if (log.firstFit || log.stop)
            return;
        const objects = testAppObjects.snapshot();
        const header = objects.find(o => o.objectName === 'parameters.freeHeader');
        const filter = header && header.menu && header.menu.filter;
        const first = filter && filter.parameterAt(0);
        const background = first && first.path.startsWith('experiment.background[');
        if (header && header.menu && header.menu.visible) {
            if (!background)
                return;
            for (const action of ['free', 'fixed']) {
                const name = 'parameters.freeHeader.' + action;
                const choice = objects.find(o => o.objectName === name);
                if (hit(choice))
                    watchClick(choice, action);
            }
            return;
        }
        if (background && hit(header.pressArea)) {
            watchClick(header.pressArea, 'header');
            return;
        }
        for (const box of objects) {
            const index = /^parameters\.free\.(\d+)$/.exec(box.objectName);
            if (!index || !hit(box))
                continue;
            const row = objects.find(o => o.objectName === 'parameters.row.' + index[1]);
            if (row && row.path.startsWith('experiment.background['))
                watchClick(box, 'box', row.path);
        }
    });
    fit.clicked.connect(() => { if (!log.firstFit) log.firstFit = freePaths(); });
    undo.clicked.connect(() => { ++log.undo; });
    return true;
})
"""
LOG = "testAppObjects.snapshot().find(o => o.objectName === 'freeBoxesObserver').log"


@pytest.fixture(autouse=True)
def fast_shown_actions(monkeypatch):
    monkeypatch.setenv('EDI_TEST_ASSISTANT_ACTION_PACE', '0.05')


def background_project(tmp_path, free):
    project = shown.fitted_project(tmp_path)
    experiment = project / 'experiments/hrpt.edi'
    prefix, data = experiment.read_text(encoding='utf-8').split('_background.intensity\n', 1)
    _, loop, measured = data.partition('\nloop_\n')
    assert loop, 'The small measured project must supply its real powder data'
    points = [
        f'{index} {position} 80{"()" if path in free else ""}'
        for index, (position, path) in enumerate(
            zip((45, 48, 51, 54, 57, 60, 63, 67), BOXES, strict=True), start=1
        )
    ]
    experiment.write_text(
        prefix.replace('()', '')
        + '_background.intensity\n'
        + '\n'.join(points)
        + '\n'
        + loop
        + measured,
        encoding='utf-8',
    )
    for structure in (project / 'structures').glob('*.edi'):
        content = structure.read_text(encoding='utf-8')
        structure.write_text(content.replace('()', ''), encoding='utf-8')
    return project


def start_playback(actor, *, stop_after_clearing=False):
    analysis = 'appBar.tab.analysis'
    actor.until(lambda row: native._unique_input_control(row, analysis, fully=True), seconds=18)
    actor.command('click', name=analysis)
    assert native.qml(actor, f'{WATCH}({json.dumps(stop_after_clearing)})'), (
        'Observe real Free menus, boxes and the Fit and Undo controls'
    )
    before = native.qml(actor, shown.SCIENCE_SNAPSHOT)
    shown.submit(actor)
    return before


def finish_playback(actor):
    outcome = shown.await_playback(actor, shown.playback_reply, seconds=160)['value']
    actor.until(
        lambda value: value['ui']['state'] == 'idle' and not value['ui']['project']['calculating'],
        seconds=20,
    )
    return outcome, native.qml(actor, LOG)


def check_first_fit(trace, wanted):
    assert trace['firstFit'] == sorted(wanted), (
        'The first real Fit click must see exactly the requested Free selection'
    )


def actions(trace):
    return [(event['action'], event['path']) for event in trace['actions']]


@pytest.mark.parametrize('keep_free', [False, True], ids=['fixed-all', 'keep-one-free'])
def test_fixing_background_uses_the_header_only_if_every_free_box_must_clear(tmp_path, keep_free):
    initial = BOXES[:3]
    wanted = (shown.SCALE, BOXES[0]) if keep_free else (shown.SCALE,)
    with shown.shown_fit(tmp_path, background_project(tmp_path, initial), wanted) as actor:
        before = start_playback(actor)
        _, trace = finish_playback(actor)

    assert before['free'] == sorted(initial), 'Start with three free and five already fixed rows'
    check_first_fit(trace, wanted)
    if keep_free:
        assert sorted(actions(trace)) == [('box', path) for path in sorted(initial[1:])], (
            'Keeping one row free must clear just the other two by their individual boxes'
        )
    else:
        assert actions(trace) == [('header', ''), ('fixed', '')], (
            'Fixing the whole category must open the header and choose Fixed once, without boxes'
        )
        assert not set(trace['actions'][-1]['free']).intersection(BOXES), (
            'The Fixed choice clears the free rows and leaves the five fixed rows fixed'
        )
        assert not trace['freedFixed'], 'The already fixed rows must stay fixed throughout'


@pytest.mark.parametrize('most', [True, False], ids=['free-all', 'few-free'])
def test_freeing_background_uses_the_header_only_if_it_saves_clicks(tmp_path, most):
    initial = BOXES[:1]
    wanted = FREE_MOST if most else BOXES[:3]
    with shown.shown_fit(tmp_path, background_project(tmp_path, initial), wanted) as actor:
        before = start_playback(actor)
        outcome, trace = finish_playback(actor)
        assert before['free'] == list(initial), 'Start with one free and seven fixed rows'
        check_first_fit(trace, wanted)
        if not most:
            assert sorted(actions(trace)) == [('box', path) for path in sorted(wanted[1:])], (
                'When the header would cost more clicks, tick only the two requested boxes'
            )
            return

        assert actions(trace)[:2] == [('header', ''), ('free', '')], (
            'Freeing most of this category must open the header and choose Free once'
        )
        assert set(trace['actions'][1]['free']).issuperset(BOXES), (
            'The visible Free choice must temporarily tick every background box'
        )
        assert sorted(actions(trace)[2:]) == [('box', path) for path in sorted(KEEP_FIXED)], (
            'Before Fit, clear each temporarily ticked extra with one real box click'
        )
        assert outcome.get('adopted'), 'The shown background fit must keep a real result'
        fitted = native.qml(actor, shown.SCIENCE_SNAPSHOT)
        assert fitted['values'] != before['values'], 'The accepted fit must change model values'
        actor.command('click', name='appBar.button.undo')
        actor.until(lambda value: not value['ui']['project']['calculating'])
        assert native.qml(actor, shown.SCIENCE_SNAPSHOT) == before, (
            'One Undo must restore all values and free flags from before the shown fit'
        )
        assert native.qml(actor, LOG)['undo'] == trace['undo'] + 1, (
            'The restoration must use exactly one ordinary Undo click'
        )


def test_stop_after_free_all_restores_every_box_before_fit(tmp_path):
    with shown.shown_fit(tmp_path, background_project(tmp_path, BOXES[:1]), FREE_MOST) as actor:
        before = start_playback(actor, stop_after_clearing=True)
        outcome, trace = finish_playback(actor)
        after = native.qml(actor, shown.SCIENCE_SNAPSHOT)

    assert actions(trace)[:2] == [('header', ''), ('free', '')], (
        'The interruption must follow a real Free all menu choice'
    )
    assert trace['stop'] and trace['stop']['after'] == 3 and trace['firstFit'] is None, (
        'Stop must land after the first clearing click and before the last clearing click or Fit'
    )
    assert len(set(trace['stop']['free']).intersection(KEEP_FIXED)) == 1, (
        'One temporary extra must still be free when Stop is clicked'
    )
    assert not outcome.get('adopted') and after == before, (
        'Stopping the shown selection must restore every value and free flag'
    )


def test_discarded_shown_fit_restores_every_box(tmp_path, monkeypatch):
    monkeypatch.setenv('EDI_TEST_ASSISTANT_ACTION_PACE', '0.2')
    project = tmp_path / 'project'
    shutil.copytree(shown.ROOT / 'tests/fixtures/fit_quality/uncertainty', project)
    with shown.shown_fit(tmp_path, project, shown.PROFILE) as actor:
        before = start_playback(actor)
        outcome, trace = finish_playback(actor)
        after = native.qml(actor, shown.SCIENCE_SNAPSHOT)

    assert trace['firstFit'] and trace['firstFit'] != before['free'], (
        'The discarded fit must use a real changed selection at its Fit click'
    )
    report = shown.fit_report(outcome)
    assert not outcome.get('adopted') and report.get('fits') and report.get('project_restored'), (
        'The physically undetermined fit must discard a real trial and restore the project'
    )
    assert after == before, 'A discarded trial must restore every value and free flag'
