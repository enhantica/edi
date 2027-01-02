"""Exercise each causal-observation escape reported by the gate review."""

import copy
import json
import operator
from pathlib import Path

import pytest

from tests.integration.py.test_gui_watchdog import SCENARIO, STEPS, checker, trace_for
from tests.integration.py.test_ui_observation_controls import frame_trace, view_trace
from tests.integration.py.ui_causal_witnesses import actions
from tests.integration.py.ui_responsiveness_oracle import (
    first_frames,
    hidden_refreshes,
    timing,
    views_that_hide,
    work_delivery,
)
from tests.integration.py.ui_trace_controls import completed_actions

CONTRACT = json.loads(
    (Path(__file__).parents[2] / 'fixtures/ui_responsiveness/contract.json').read_text()
)


def exclusion_escape(case):
    trace = trace_for(170, ((20, 100),))
    if case == 'missing-callback':
        return [r for r in trace if not r['event'].startswith('measurement-')]
    if case == 'reentrant-builder':
        trace.append({'event': 'build', 't_ms': 50})
    elif case == 'overbroad-transition':
        for i, row in enumerate(r for r in trace if r['event'] == 'step'):
            row['t_ms'] = 50 + i
    elif case == 'wrong-callback':
        next(r for r in trace if r['event'] == 'measurement-enter')['callback'] = 'publish'
    return sorted(trace, key=operator.itemgetter('t_ms'))


@pytest.mark.parametrize(
    'case', ['missing-callback', 'reentrant-builder', 'overbroad-transition', 'wrong-callback']
)
def test_exclusion_semantic_escapes_are_rejected(case):
    with pytest.raises(AssertionError):
        timing(exclusion_escape(case), SCENARIO, STEPS)


@pytest.mark.parametrize(
    'case', ['missing-callback', 'reentrant-builder', 'overbroad-transition', 'wrong-callback']
)
def test_production_checker_rejects_exclusion_semantic_escapes(tmp_path, case):
    assert checker(tmp_path, exclusion_escape(case)) is False, (
        'Exclusions require measurement callbacks without reentrant app work'
    )


def test_control_cannot_borrow_an_unrelated_later_stall():
    trace = trace_for(10)
    trace = [r for r in trace if r['event'] not in {'tick', 'complete'}]
    trace += [{'event': 'tick', 't_ms': t} for t in range(0, 171, 10)]
    trace += [
        {'event': 'block-begin', 'thread': 'gui', 't_ms': 5},
        {'event': 'block-end', 'thread': 'gui', 't_ms': 155},
        {'event': 'tick', 't_ms': 400},
        {'event': 'complete', 'scenario': SCENARIO, 't_ms': 400},
    ]
    with pytest.raises(AssertionError, match='suppresses ticks'):
        timing(sorted(trace, key=operator.itemgetter('t_ms')), SCENARIO, STEPS, control=True)


def action_trace(scenario):
    trace = [
        {'event': 'input', 'identity': 'fixture'},
        {'event': 'begin', 't_ms': -1},
        {'event': 'complete', 't_ms': len(CONTRACT['scenarios'][scenario]) * 100},
    ]
    selection = 10
    for i, name in enumerate(CONTRACT['scenarios'][scenario]):
        delta = -1 if '-previous-' in name else 1
        trace += [
            {
                'event': 'action',
                'name': name,
                'request': i,
                't_ms': i * 100,
                'before_selection': selection,
            },
            {'event': 'step', 'name': name, 'request': i, 't_ms': i * 100 + 2},
            {
                'event': 'state',
                'request': i,
                't_ms': i * 100 + 1,
                'input': 'fixture',
                'page': name.removeprefix('page-')
                if scenario == 'e58-pages'
                else name.split('-')[0],
                'tab': 'pattern',
                'selection': selection + delta,
            },
        ]
        selection += delta
    return completed_actions(trace, scenario)


@pytest.mark.parametrize('scenario', ['e58-pages', 'e58-banks', 'e58-pattern'])
def test_native_action_positive_transitions(scenario):
    actions(action_trace(scenario), scenario, CONTRACT['scenarios'][scenario])


@pytest.mark.parametrize('scenario', ['e58-pages', 'e58-banks', 'e58-pattern'])
def test_noop_actions_do_not_pass_on_step_labels(scenario):
    trace = action_trace(scenario)
    for row in trace:
        if row['event'] == 'state':
            row['page'], row['selection'] = 'home', 10
    with pytest.raises(AssertionError):
        actions(trace, scenario, CONTRACT['scenarios'][scenario])


def test_slow_pattern_actions_are_not_rapid_navigation():
    trace = action_trace('e58-pattern')
    for row in trace:
        if 't_ms' in row:
            row['t_ms'] *= 10
    with pytest.raises(AssertionError, match='rapid navigation'):
        actions(trace, 'e58-pattern', CONTRACT['scenarios']['e58-pattern'])
    actions(trace, 'e58-pattern', CONTRACT['scenarios']['e58-pattern'], enforce_pace=False)


def never_hidden_trace(*rows):
    views = [{'kind': kind, 'shown': shown} for kind, shown in rows]
    return [{'event': 'hidden-before', 'views': [{'kind': 'V1', 'shown': False}, *views]}]


def test_only_the_two_views_that_never_hide_are_left_out():
    asked = views_that_hide(never_hidden_trace(('V9', True)), CONTRACT)
    assert CONTRACT['views'].keys() - asked == {'V9', 'V16'}, (
        'Every kind of view but the Parameters table and the assistant panel needs a hidden one'
    )


@pytest.mark.parametrize(
    'rows',
    [
        [('V9', False)],
        [('V9', True), ('V9', False)],
        [('V9', True), ('V16', False)],
        [],
    ],
    ids=['table-hidden', 'second-table', 'assistant-in-a-page', 'table-missing'],
)
def test_a_view_that_can_hide_again_is_not_left_out(rows):
    with pytest.raises(AssertionError, match='catch up like every other view'):
        views_that_hide(never_hidden_trace(*rows), CONTRACT)


def unchanged_input(trace, drawn):
    """The hidden view's input does not change; it was drawn so often before it is shown."""
    trace = [
        r
        for r in trace
        if not (r['event'] in {'input-change', 'invalidate'} and r.get('view') == 'hidden')
    ]
    for row in trace:
        for view in [*row.get('views', []), row]:
            if view.get('view') == 'hidden' and 'input_generation' in view:
                view.update(input_generation=0, input_hash='view-input-0', generation=0)
                view.update(refreshes=drawn, uploads=drawn)
    shown = next(r for r in trace if r['event'] == 'shown-after')
    shown.update(wanted_generation=0, shown_input_hash='view-input-0')
    return trace, shown


@pytest.mark.parametrize('work', [0, 1])
def test_a_view_never_drawn_may_draw_its_unchanged_input_once(work):
    trace, shown = unchanged_input(view_trace(), 0)
    shown.update(refreshes=work, uploads=work)
    hidden_refreshes(trace, ['V1'])


@pytest.mark.parametrize(
    ('drawn', 'refreshes', 'uploads'),
    [(0, 2, 2), (0, 1, 0), (1, 2, 2)],
    ids=['drawn-twice', 'not-uploaded', 'drawn-before'],
)
def test_an_unchanged_view_is_not_drawn_again(drawn, refreshes, uploads):
    trace, shown = unchanged_input(view_trace(), drawn)
    shown.update(refreshes=refreshes, uploads=uploads)
    with pytest.raises(AssertionError, match='catches up once'):
        hidden_refreshes(trace, ['V1'])


def sliding_trace(**changes):
    """An output that is in a frame at once, in a tab that stands still 250 ms later."""
    times = {'framed': 60, 'stands': 262, 'swapped': 270, 'drawn': False, 'dirty': False} | changes
    trace = view_trace()
    view = CONTRACT['builders'][0]
    swap = next(r for r in trace if r['event'] == 'swap' and r['view'] == view)
    swap['t_ms'] = times['swapped']
    next(r for r in trace if r['event'] == 'render' and r['frame'] == swap['frame'])['t_ms'] = (
        times['swapped']
    )
    trace.append({
        'event': 'view-render',
        'view': view,
        'generation': swap['generation'],
        'drawn': times['drawn'],
        'dirty': times['dirty'],
        't_ms': times['framed'],
    })
    if times['stands'] is not None:
        trace.append({'event': 'show', 'view': view, 't_ms': times['stands']})
    return trace


def test_the_slide_of_a_new_tab_is_not_the_output_being_late():
    work_delivery(sliding_trace())


@pytest.mark.parametrize(
    'changes',
    [
        {'stands': None},
        {'framed': 200},
        {'dirty': True},
        {'drawn': True},
        {'stands': 100},
        {'stands': 500, 'swapped': 510},
    ],
    ids=[
        'no-slide',
        'late-frame',
        'old-content',
        'already-drawn',
        'late-after-slide',
        'long-slide',
    ],
)
def test_a_late_output_is_refused_beside_a_sliding_tab(changes):
    with pytest.raises(AssertionError, match='coalescing bound'):
        work_delivery(sliding_trace(**changes))


@pytest.mark.parametrize('case', ['optional', 'unknown', 'never-superseded'])
def test_the_builders_are_the_ones_the_app_has(case):
    trace = view_trace()
    first = CONTRACT['superseded_builders'][0]
    if case == 'never-superseded':
        trace = [
            r
            for r in trace
            if not (
                r.get('builder') == first
                and (r['event'] == 'supersede' or r.get('generation') == 1)
            )
        ]
    else:
        name = CONTRACT['optional_builders'][0] if case == 'optional' else 'another-builder'
        copies = [copy.deepcopy(r) for r in trace if r.get('builder') == first]
        for row in copies:
            row.update(builder=name, view=name)
            if row['event'] == 'swap':
                row['frame'] = 900
                trace.append({'event': 'render', 'frame': 900, 't_ms': row['t_ms']})
        trace += copies
    if case == 'optional':
        work_delivery(trace)
        return
    message = 'known data-sized builders' if case == 'unknown' else 'exercises supersession'
    with pytest.raises(AssertionError, match=message):
        work_delivery(trace)


def without_tab(trace, view='hidden'):
    census = next(r for r in trace if r['event'] == 'census')
    next(r for r in census['views'] if r['view'] == view)['reachable'] = False


def test_a_view_without_a_tab_need_not_be_shown():
    trace = view_trace()
    lists = {
        'hierarchy': 'objects',
        'census': 'views',
        'hidden-before': 'views',
        'hidden-after': 'views',
    }
    for row in trace:
        if row['event'] in lists:
            rows = row[lists[row['event']]]
            rows.append({**next(r for r in rows if r['view'] == 'hidden'), 'view': 'no-tab'})
    for row in [r for r in trace if r.get('view') == 'hidden']:
        if row['event'] in {'input-change', 'invalidate'}:
            trace.append({**row, 'view': 'no-tab'})
    with pytest.raises(AssertionError, match='shown-before'):
        hidden_refreshes(trace, ['V1'])
    without_tab(trace, 'no-tab')
    hidden_refreshes(trace, ['V1'])


@pytest.mark.parametrize(
    'case',
    [
        'consistent-omission',
        'wrong-visibility',
        'between-snapshots',
        'show-before-hide',
        'duplicate-generation',
        'unrelated-lazy',
        'shown-without-tab',
    ],
)
def test_hidden_instance_and_lifecycle_escapes(case):
    trace = view_trace()

    def event(name):
        return next(r for r in trace if r['event'] == name)

    if case == 'consistent-omission':
        for name in ('census', 'hidden-before', 'hidden-after'):
            event(name)['views'] = [r for r in event(name)['views'] if r['view'] != 'hidden']
    elif case == 'wrong-visibility':
        event('hierarchy')['objects'][0]['page'] = 'analysis'
    elif case == 'between-snapshots':
        event('shown-before')['refreshes'] = 2
        event('shown-after')['refreshes'] = 3
    elif case == 'show-before-hide':
        event('shown-before')['t_ms'] = 0
    elif case == 'duplicate-generation':
        event('data-change')['generation'] = 2
    elif case == 'unrelated-lazy':
        event('lazy-created')['view'] = 'omitted'
    elif case == 'shown-without-tab':
        without_tab(trace)
    with pytest.raises(AssertionError):
        hidden_refreshes(trace, ['V1'])


@pytest.mark.parametrize(
    'case',
    [
        'omitted-builder',
        'false-scaling',
        'inorder-only',
        'invented-supersede',
        'render-clock',
        'mixed-full-range',
    ],
)
def test_complete_causal_work_escapes(case):
    trace = view_trace()

    def event(name):
        return next(r for r in trace if r['event'] == name)

    if case == 'omitted-builder':
        trace = [r for r in trace if r.get('builder') != CONTRACT['builders'][-1]]
    elif case == 'false-scaling':
        event('build').update(scales=False, thread='gui')
    elif case == 'inorder-only':
        event('result-arrival')['t_ms'] = 9
    elif case == 'invented-supersede':
        event('supersede')['generation'] = 9
    elif case == 'render-clock':
        event('render')['t_ms'] = 999
    elif case == 'mixed-full-range':
        bad = copy.deepcopy(event('model-change'))
        bad.update(first=0, last=9)
        trace.append(bad)
    with pytest.raises(AssertionError):
        work_delivery(trace)


def test_changed_last_row_is_a_valid_strict_incremental_range():
    trace = view_trace()
    event = next(r for r in trace if r['event'] == 'model-change')
    event.update(first=9, last=9, changed_range=[9, 9])
    work_delivery(trace)


@pytest.mark.parametrize(
    'case',
    [
        'unrendered-settled',
        'premature-settled',
        'invisible-pane',
        'late-layout',
        'delayed-action-boundary',
    ],
)
def test_both_frames_are_bound_to_actual_rendered_data(case):
    trace = frame_trace()
    first = next(r for r in trace if r['event'] == 'frame' and r['phase'] == 'first')
    settled = next(r for r in trace if r['event'] == 'frame' and r['phase'] == 'settled')
    if case == 'unrendered-settled':
        settled['frame'] = 9999
    elif case == 'premature-settled':
        next(r for r in trace if r['event'] == 'presented')['t_ms'] = 99
    elif case == 'invisible-pane':
        settled['visible']['bragg'] = False
    elif case == 'late-layout':
        settled['geometry']['bragg'][1] += 5
    elif case == 'delayed-action-boundary':
        next(r for r in trace if r['event'] == 'action')['t_ms'] = -5
        trace.insert(0, {'event': 'render', 'frame': 999, 't_ms': -1, 'request': first['request']})
    with pytest.raises(AssertionError):
        first_frames(trace)
