"""Witness the header and individual Free-box clicks of a shown Auto fit."""

import json
import shutil

import pytest

from tests.system.app import test_visible_staged_fit as shown
from tests.system.py import test_e11_t5_dev_native_integration as native

BOXES = tuple(f'experiment.background[{n}].intensity' for n in range(1, 9))
FREE_MOST = BOXES[:6]
KEEP_FIXED = BOXES[6:]
BANK = 'experiment:bank_a'
BANK_A = tuple(f'experiments[bank_a].background[{n}].intensity' for n in range(1, 7))
BANK_B = tuple(f'experiments[bank_b].background[{n}].intensity' for n in range(1, 3))

WATCH = r"""
(function (stopAfterClearing, hiddenBank) {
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
    const log = {actions: [], fits: [], stop: null, undo: 0, freedFixed: [],
                 hiddenBackground: [], hiddenChanges: []};
    watch.log = log;
    const isBackground = item => item && item.path.includes('.background[');
    const currentFilter = () => named('parameters.list').sourceModel;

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
        if (isBackground(item) && !item.free)
            item.freeChanged.connect(() => {
                if (!log.fits.length && item.free)
                    log.freedFixed.push(item.path);
            });
    }
    if (hiddenBank) {
        const observed = new Set();
        function watchHiddenBank() {
            for (let row = 0; row < table.count; ++row) {
                const item = table.item(row, 'parameter');
                if (item.blockKind !== 'experiment' || item.blockName !== hiddenBank
                        || observed.has(item))
                    continue;
                observed.add(item);
                if (item.free)
                    log.hiddenChanges.push([item.path, item.free]);
                item.freeChanged.connect(() => log.hiddenChanges.push([item.path, item.free]));
            }
        }
        watchHiddenBank();
        table.modelReset.connect(watchHiddenBank);
        table.rowsInserted.connect(watchHiddenBank);
        const filter = currentFilter();
        log.hiddenBackground = [...observed].filter(item => isBackground(item) && item.fittable)
            .map(item => [item.path, item.fittable, item.free, filter.shows(item)])
            .sort((left, right) => left[0].localeCompare(right[0]));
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
            log.actions.push({action, path, free: freePaths(), afterFits: log.fits.length});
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
        const objects = testAppObjects.snapshot();
        const clear = objects.find(o => (o.objectName === 'parameters.clearFilters'
            || o.objectName === 'parameters.clearFiltersBelow') && hit(o));
        if (clear) {
            watchClick(clear, 'clearFilters');
            return;
        }
        const header = objects.find(o => o.objectName === 'parameters.freeHeader');
        const filter = header && header.menu && header.menu.filter;
        const first = filter && filter.parameterAt(0);
        const background = isBackground(first);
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
            if (isBackground(row))
                watchClick(box, 'box', row.path);
        }
    });
    fit.clicked.connect(() => {
        const filter = currentFilter();
        log.fits.push({free: freePaths(), datablockFilter: filter.datablockFilter,
                       nameFilter: filter.nameFilter, variability: filter.variability});
    });
    undo.clicked.connect(() => { ++log.undo; });
    return true;
})
"""
LOG = "testAppObjects.snapshot().find(o => o.objectName === 'freeBoxesObserver').log"

SET_FILTERS = """
(function (settings) {
    const named = name => testAppObjects.snapshot().find(o => o.objectName === name);
    const filter = named('parameters.list').sourceModel;
    if ('datablockFilter' in settings) {
        const index = filter.datablocks.indexOf(settings.datablockFilter);
        if (index < 0)
            return false;
        named('parameters.datablock').activated(index);
    }
    if ('variability' in settings)
        named('parameters.variability').activated(settings.variability);
    if ('nameFilter' in settings)
        filter.nameFilter = settings.nameFilter;
    return Object.entries(settings).every(([key, value]) => filter[key] === value);
})
"""

SNAPSHOT = f"""(() => {{
    const science = {shown.SCIENCE_SNAPSHOT};
    const table = Session.project.parameters;
    const su = {{}};
    for (let row = 0; row < table.count; ++row) {{
        const item = table.item(row, 'parameter');
        su[item.path] = item.hasUncertainty ? item.uncertainty : null;
    }}
    science.su = su;
    return science;
}})()"""


@pytest.fixture(autouse=True)
def fast_shown_actions(monkeypatch):
    monkeypatch.setenv('EDI_TEST_ASSISTANT_ACTION_PACE', '0.05')


def background_bank(source, positions, free=()):
    prefix, data = source.split('_background.intensity\n', 1)
    _, loop, measured = data.partition('\nloop_\n')
    assert loop, 'The small measured project must supply its real powder data'
    points = [
        f'{index} {position} 80{"()" if BOXES[index - 1] in free else ""}'
        for index, position in enumerate(positions, start=1)
    ]
    return (
        prefix.replace('()', '')
        + '_background.intensity\n'
        + '\n'.join(points)
        + '\n'
        + loop
        + measured
    )


def background_project(tmp_path, free=(), *, joint=False):
    project = shown.fitted_project(tmp_path)
    experiment = project / 'experiments/hrpt.edi'
    source = experiment.read_text(encoding='utf-8')
    if joint:
        experiment = experiment.rename(experiment.with_name('bank_a.edi'))
        experiment.write_text(
            background_bank(source, (45, 49, 53, 57, 62, 67)).replace(
                'data_hrpt', 'data_bank_a', 1
            ),
            encoding='utf-8',
        )
        experiment.with_name('bank_b.edi').write_text(
            background_bank(source, (45, 67)).replace('data_hrpt', 'data_bank_b', 1),
            encoding='utf-8',
        )
        analysis = project / 'analysis/analysis.edi'
        content = analysis.read_text(encoding='utf-8')
        assert '_fitting_mode.type single' in content, 'Author an explicit joint fitting mode'
        analysis.write_text(
            content.replace('_fitting_mode.type single', '_fitting_mode.type joint'),
            encoding='utf-8',
        )
    else:
        experiment.write_text(
            background_bank(source, (45, 48, 51, 54, 57, 60, 63, 67), free), encoding='utf-8'
        )
    for structure in (project / 'structures').glob('*.edi'):
        content = structure.read_text(encoding='utf-8')
        structure.write_text(content.replace('()', ''), encoding='utf-8')
    return project


def start_playback(actor, *, stop_after_clearing=False, filters=None, hidden_bank=''):
    analysis = 'appBar.tab.analysis'
    actor.until(lambda row: native._unique_input_control(row, analysis, fully=True), seconds=18)
    actor.command('click', name=analysis)
    if filters:
        assert native.qml(actor, f'{SET_FILTERS}({json.dumps(filters)})'), (
            'The Analysis picker or search field must apply the requested filter'
        )
    args = [json.dumps(stop_after_clearing), json.dumps(hidden_bank)]
    assert native.qml(actor, f'{WATCH}({", ".join(args)})'), (
        'Observe real Free menus, boxes and the Fit and Undo controls'
    )
    before = native.qml(actor, SNAPSHOT)
    shown.submit(actor)
    return before


def finish_playback(actor):
    outcome = shown.await_playback(actor, shown.playback_reply, seconds=160)['value']
    actor.until(
        lambda value: value['ui']['state'] == 'idle' and not value['ui']['project']['calculating'],
        seconds=20,
    )
    return outcome, native.qml(actor, LOG)


def check_fit_selection(trace, wanted):
    assert trace['fits'] and trace['fits'][0]['free'] == sorted(wanted), (
        'The first real Fit click must see exactly the requested Free selection'
    )
    assert all(set(fit['free']).issubset(wanted) for fit in trace['fits']), (
        'Later Fit clicks must not fit any temporary extra boxes'
    )


def check_adopted(outcome):
    report = shown.fit_report(outcome)
    assert outcome.get('adopted') and report.get('fits'), (
        f'The shown Auto fit must adopt a real result. Read {report["status"]!r}'
    )
    return report


def actions(trace):
    return [
        (event['action'], event['path'])
        for event in trace['actions']
        if not event['afterFits'] and event['action'] != 'clearFilters'
    ]


def check_filter_reset(trace):
    kinds = [event['action'] for event in trace['actions']]
    assert kinds and kinds[0] == 'clearFilters' and kinds.count('clearFilters') == 1, (
        'Clear the user filter through its visible control before changing the first Free box'
    )
    assert all(not fit['nameFilter'] and fit['variability'] == 0 for fit in trace['fits']), (
        'Every Fit must see the cleared search and All parameters variability'
    )


@pytest.mark.parametrize('keep_free', [False, True], ids=['fixed-all', 'keep-one-free'])
def test_fixing_background_uses_the_header_only_if_every_free_box_must_clear(tmp_path, keep_free):
    initial = BOXES[:3]
    wanted = (shown.SCALE, BOXES[0]) if keep_free else (shown.SCALE,)
    filters = {'nameFilter': 'experiment.'} if keep_free else None
    with shown.shown_fit(tmp_path, background_project(tmp_path, initial), wanted) as actor:
        before = start_playback(actor, filters=filters)
        outcome, trace = finish_playback(actor)

    assert before['free'] == sorted(initial), 'Start with three free and five already fixed rows'
    check_adopted(outcome)
    check_fit_selection(trace, wanted)
    if keep_free:
        check_filter_reset(trace)
        assert len(trace['fits']) > 1 and any(
            event['afterFits'] and event['action'] == 'box' for event in trace['actions']
        ), 'Observe the later background box clicks of the multi-stage fit'
        assert sorted(actions(trace)) == [('box', path) for path in sorted(initial[1:])], (
            'Keeping one row free must clear just the other two by their individual boxes'
        )
    else:
        assert actions(trace) == [('header', ''), ('fixed', '')], (
            'Fixing the whole category must open the header and choose Fixed once, without boxes'
        )
        assert not set(trace['actions'][1]['free']).intersection(BOXES), (
            'The Fixed choice clears the free rows and leaves the five fixed rows fixed'
        )
        assert not trace['freedFixed'], 'The already fixed rows must stay fixed throughout'


@pytest.mark.parametrize('most', [True, False], ids=['free-all', 'few-free'])
def test_freeing_background_uses_the_header_only_if_it_saves_clicks(tmp_path, most):
    initial = BOXES[:1]
    wanted = FREE_MOST if most else BOXES[:3]
    with shown.shown_fit(tmp_path, background_project(tmp_path, initial), wanted) as actor:
        original_title = native.qml(actor, 'Session.project.title')
        title = 'User title before Auto fit'
        if most:
            assert native.qml(
                actor,
                f'(() => {{ Session.project.title = {json.dumps(title)}; '
                f'return Session.project.title === {json.dumps(title)}; }})()',
            ), 'Seed a normal user title edit before the fit'
        before = start_playback(actor, filters=None if most else {'variability': 2})
        outcome, trace = finish_playback(actor)
        assert before['free'] == list(initial), 'Start with one free and seven fixed rows'
        check_adopted(outcome)
        check_fit_selection(trace, wanted)
        if not most:
            check_filter_reset(trace)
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
        fitted = native.qml(actor, SNAPSHOT)
        assert fitted['values'] != before['values'], 'The accepted fit must change model values'
        actor.command('click', name='appBar.button.undo')
        actor.until(lambda value: not value['ui']['project']['calculating'])
        assert native.qml(actor, SNAPSHOT) == before, (
            'One Undo must restore all values, uncertainties and Free flags from before the fit'
        )
        assert native.qml(actor, LOG)['undo'] == trace['undo'] + 1, (
            'The restoration must use exactly one ordinary Undo click'
        )
        assert native.qml(actor, 'Session.project.title') == title, (
            'Undo of the fit must leave the preceding user title edit intact'
        )
        actor.command('click', name='appBar.button.undo')
        assert native.qml(actor, 'Session.project.title') == original_title, (
            'The preceding user edit must still be the next Undo step'
        )


def test_joint_fit_keeps_the_hidden_bank_fixed_with_a_datablock_filter(tmp_path):
    with shown.shown_fit(tmp_path, background_project(tmp_path, joint=True), BANK_A) as actor:
        before = start_playback(actor, filters={'datablockFilter': BANK}, hidden_bank='bank_b')
        outcome, trace = finish_playback(actor)
        after = native.qml(actor, SNAPSHOT)

    assert not before['free'] and trace['hiddenBackground'] == [
        [path, True, False, False] for path in BANK_B
    ], 'Start with two fittable, fixed background rows excluded by the Datablock picker'
    assert not trace['hiddenChanges'] and not set(after['free']).intersection(BANK_B), (
        'No Free flag of the bank hidden by the Datablock picker may change'
    )
    assert check_adopted(outcome)['status'] == 'completed', 'The joint Auto fit must complete'
    assert trace['fits'] and all(
        fit['free'] == list(BANK_A) and fit['datablockFilter'] == BANK for fit in trace['fits']
    ), 'Each joint Fit must use the six requested bank A boxes with its Datablock selected'


def test_stop_after_free_all_restores_every_box_before_fit(tmp_path):
    with shown.shown_fit(tmp_path, background_project(tmp_path, BOXES[:1]), FREE_MOST) as actor:
        before = start_playback(actor, stop_after_clearing=True)
        outcome, trace = finish_playback(actor)
        after = native.qml(actor, SNAPSHOT)

    assert actions(trace)[:2] == [('header', ''), ('free', '')], (
        'The interruption must follow a real Free all menu choice'
    )
    assert (
        trace['stop'] and trace['stop']['after'] == len(actions(trace)) == 3 and not trace['fits']
    ), 'Stop must land after the first clearing click and before the last clearing click or Fit'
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
        after = native.qml(actor, SNAPSHOT)

    assert trace['fits'] and trace['fits'][0]['free'] != before['free'], (
        'The discarded fit must use a real changed selection at its Fit click'
    )
    report = shown.fit_report(outcome)
    assert not outcome.get('adopted') and report.get('fits') and report.get('project_restored'), (
        'The physically undetermined fit must discard a real trial and restore the project'
    )
    assert after == before, 'A discarded trial must restore every value and free flag'
