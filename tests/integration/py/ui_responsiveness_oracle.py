"""Independent interval arithmetic and render/refresh invariants for UI traces."""

import math
from collections import defaultdict

from tests.integration.py import ui_causal_witnesses as causal


def require(condition, message):
    assert condition, 'UI observation must satisfy the declared requirement: ' + message


def events(trace, name):
    return [row for row in trace if row['event'] == name]


def one(trace, name):
    rows = events(trace, name)
    require(len(rows) == 1, 'one ' + name + ' event is required')
    return rows[0]


def timing(trace, scenario, steps, *, control=False, enforce_limit=True):
    clock = one(trace, 'clock')
    owner = causal.gui_thread(trace)
    require(
        (clock['clock'], clock['unit'], clock['tick_ms']) == ('monotonic', 'ms', 10),
        'S5 uses monotonic milliseconds and a nominal ten millisecond timer',
    )
    times = [row['t_ms'] for row in trace]
    require(
        all(type(t) in {int, float} and math.isfinite(t) for t in times),
        'timestamps are finite clock values',
    )
    require(times == sorted(times), 'recording preserves monotonic event order')
    begin, end = one(trace, 'begin'), one(trace, 'complete')
    require(begin['scenario'] == end['scenario'] == scenario, 'scenario identity is consistent')
    require(end['t_ms'] > begin['t_ms'], 'the scenario has a nonempty measured interval')
    observed = events(trace, 'step')
    require([row['name'] for row in observed] == steps, 'every ordered scenario step completes')
    require(
        all(begin['t_ms'] <= row['t_ms'] <= end['t_ms'] for row in observed),
        'all scenario steps occur inside the measured interval',
    )
    ticks = [row['t_ms'] for row in events(trace, 'tick')]
    require(len(ticks) >= 3 and ticks == sorted(set(ticks)), 'real timer endpoints are distinct')
    require(
        ticks[0] <= begin['t_ms'] and ticks[-1] >= end['t_ms'],
        'timer endpoints bracket the whole scenario including the end transition',
    )
    spans, pending = [], None
    for row in trace:
        if row['event'] == 'tool-begin':
            require(pending is None, 'measurement markers cannot nest')
            pending = row
        elif row['event'] == 'tool-end':
            require(
                pending is not None and pending['id'] == row['id'],
                'measurement markers pair by identity',
            )
            require(row['t_ms'] >= pending['t_ms'], 'measurement duration is nonnegative')
            spans.append((pending['t_ms'], row['t_ms'], row['id']))
            pending = None
    require(pending is None, 'an unmatched marker cannot hide the rest of the run')
    causal.exclusions(trace, spans)
    gaps = []
    for left, right in zip(ticks, ticks[1:], strict=False):
        if right < begin['t_ms'] or left > end['t_ms']:
            continue
        excluded = sum(max(0, min(right, stop) - max(left, start)) for start, stop, _ in spans)
        gaps.append(max(0, right - left - excluded - 10))
    if control:
        block, release = one(trace, 'block-begin'), one(trace, 'block-end')
        require(
            block['thread'] == release['thread'] == owner,
            'the deliberate block executes on the GUI thread',
        )
        require(
            begin['t_ms'] <= block['t_ms'] < release['t_ms'] <= end['t_ms'],
            'the complete deliberate block lies inside the scenario',
        )
        require(release['t_ms'] - block['t_ms'] >= 150, 'the control really blocks for 150 ms')
        require(
            all(stop <= block['t_ms'] or start >= release['t_ms'] for start, stop, _ in spans),
            'the block cannot be excluded as measurement-tool work',
        )
    if control:
        causal.block_interval(trace, ticks, spans)
    if control or enforce_limit:
        require(max(gaps) <= 100, 'U8 permits no counted gap strictly over 100 ms')


def indexed(rows):
    result = {row['view']: row for row in rows}
    require(len(result) == len(rows) and bool(result), 'every view instance has a unique identity')
    return result


def hidden_inputs(trace, starts, ends, hidden, interval):
    before, after = interval
    # Input observations are independent of invalidations and completed work.
    changes = defaultdict(list)
    for change in events(trace, 'data-change'):
        view = change.get('view')
        if view is None:
            continue  # The series index can change independently of any one consumer.
        require(view in starts, 'each view input change identifies its initialized consumer')
        if view in hidden and before < change['t_ms'] < after:
            changes[view].append(change)

    dirty = {}
    for view in hidden:
        initial = starts[view].get('input_hash')
        final = ends[view].get('input_hash')
        require(
            all(isinstance(digest, str) and digest.strip() for digest in (initial, final)),
            'every hidden view has independent input observations at both boundaries',
        )
        history = changes[view]
        if history:
            generations = [r['generation'] for r in history]
            require(
                generations == sorted(set(generations)),
                'each view observes distinct ordered input generations',
            )
            require(
                all(r['before_hash'] != r['after_hash'] for r in history)
                and [initial, *(r['after_hash'] for r in history)]
                == [*(r['before_hash'] for r in history), final],
                'each view input history joins changed bytes to both native snapshots',
            )
            dirty[view] = history
        else:
            require(initial == final, 'a changed hidden view input cannot omit its history')
    require(
        any(len(history) >= 3 for history in dirty.values()),
        'repeated actual changes to one hidden input exercise dirty coalescing',
    )
    return dirty


def hidden_refreshes(trace, kinds):
    causal.lifecycle(trace)
    census = indexed(one(trace, 'census')['views'])
    before, after = one(trace, 'hidden-before'), one(trace, 'hidden-after')
    starts, ends = indexed(before['views']), indexed(after['views'])
    require(starts.keys() == ends.keys() == census.keys(), 'no initialized instance is omitted')
    steps = {row['name']: row['t_ms'] for row in events(trace, 'step')}
    require(
        steps['fit-running'] <= before['t_ms'] < after['t_ms'] <= steps['fit-ended'],
        'hidden counters are observed during a genuinely running fit',
    )
    hidden = {key for key, row in starts.items() if row['shown'] is False}
    require(
        bool(hidden) and len(hidden) < len(starts), 'both hidden and visible views are observed'
    )
    dirty = hidden_inputs(trace, starts, ends, hidden, (before['t_ms'], after['t_ms']))
    require(
        not any(
            row['view'] in hidden and before['t_ms'] < row['t_ms'] < after['t_ms']
            for row in events(trace, 'request')
        ),
        'U5 hidden views do not request builders',
    )
    for key, start in starts.items():
        end = ends[key]
        require(end['shown'] == start['shown'], 'visibility is stable during the hidden interval')
        if key in hidden:
            require(
                (end['refreshes'], end['uploads']) == (start['refreshes'], start['uploads']),
                'U1 hidden builders and uploads perform zero work: ' + key,
            )
        else:
            require(
                end['refreshes'] > start['refreshes'] and end['uploads'] > start['uploads'],
                'positive visible observations reject disabled counters: ' + key,
            )
    invalidations = defaultdict(list)
    for invalidation in events(trace, 'invalidate'):
        if before['t_ms'] < invalidation['t_ms'] < after['t_ms']:
            invalidations[invalidation['view']].append(invalidation)
    require(
        invalidations.keys() == dirty.keys(),
        'only hidden views with changed input are invalidated during the interval',
    )
    shown_before = indexed(events(trace, 'shown-before'))
    shown_after = indexed(events(trace, 'shown-after'))
    require(
        shown_before.keys() == shown_after.keys() == hidden,
        'each retained hidden view is subsequently shown with a native counter pair',
    )
    for view in hidden:
        start, end = shown_before[view], shown_after[view]
        require(start['shown'] is False and end['shown'] is True, 'the real shown chain changes')
        require(after['t_ms'] < start['t_ms'] < end['t_ms'], 'show follows the hidden interval')
        require(
            (start['refreshes'], start['uploads'])
            == (ends[view]['refreshes'], ends[view]['uploads']),
            'hidden counters cannot rise before showing',
        )
        require(
            start.get('input_hash') == end.get('input_hash') == ends[view]['input_hash'],
            'show and catch-up observe the final input from the hidden interval',
        )
        if view in dirty:
            history = dirty[view]
            observed = invalidations[view]
            require(
                len(observed) == len(history)
                and all(
                    r['generation'] == change['generation']
                    and r['after_hash'] == change['after_hash']
                    and change['t_ms'] <= r['t_ms']
                    for r, change in zip(observed, history, strict=True)
                ),
                'each dirty view is invalidated by its own changed input generations and bytes',
            )
            require(
                end['refreshes'] - start['refreshes'] == end['uploads'] - start['uploads'] == 1,
                'U1 showing a dirty view performs exactly one completed catch-up',
            )
            require(
                end['generation'] == end['wanted_generation'] == history[-1]['generation'],
                'catch-up consumes the newest generation of that view input',
            )
        else:
            require(
                (end['refreshes'], end['uploads']) == (start['refreshes'], start['uploads']),
                'showing a hidden view with unchanged input performs no refresh or upload',
            )
            require(
                not any(
                    r['event']
                    in {
                        'data-change',
                        'invalidate',
                        'request',
                        'build',
                        'built',
                        'deliver',
                        'swap',
                        'view-build',
                        'view-refresh',
                        'view-publication',
                    }
                    and r.get('view') == view
                    and before['t_ms'] < r['t_ms'] <= end['t_ms']
                    for r in trace
                ),
                'unchanged hidden input triggers no invalidation or snapshot work through show',
            )
    require(
        set(kinds) <= {census[view]['kind'] for view in hidden},
        'every claimed data-view kind has a hidden instance in the census',
    )
    require(
        any(r['view'] in dirty for r in events(trace, 'lazy-created')),
        'a previously lazy view exercises changed-input catch-up',
    )


def work_delivery(trace):
    causal.delivery(trace)


def first_frames(trace):
    navigations = events(trace, 'step')
    requests = [row['request'] for row in navigations]
    require(
        len(requests) == 40 and len(set(requests)) == 40,
        'ten Next and Previous actions run on both pages',
    )
    frame_pairs = list(causal.rendered_navigation(trace, navigations))
    require(bool(frame_pairs), 'actual frameSwapped events independently witness the first frame')
    for first, settled in frame_pairs:
        for frame in (first,) if settled is None else (first, settled):
            require(
                frame['witness'] == 'afterSynchronizing/frameSwapped',
                'scene-sync geometry belongs to an actual rendered frame',
            )
            require(
                set(frame['panes']) == {'pattern', 'bragg', 'residual'},
                'the complete powder pane set is present',
            )
            require(
                set(frame['axes']) == {'x', 'intensity', 'residual'},
                'every required axis is present',
            )
            require(
                set(frame['geometry'])
                == {'pattern', 'bragg', 'residual', 'x', 'intensity', 'residual-axis'},
                'the geometry observes every pane and axis explicitly',
            )
            require(
                all(
                    len(rect) == 4
                    and all(math.isfinite(x) for x in rect)
                    and rect[2] > 0
                    and rect[3] > 0
                    for rect in frame['geometry'].values()
                ),
                'no missing or zero-size pane can pass by equality',
            )
        if settled is not None:
            require(
                first['geometry'] == settled['geometry'],
                'U7 data arrival preserves the first complete layout',
            )
    for page in ('experiment', 'analysis'):
        page_steps = [row for row in navigations if row['name'].startswith(page + '-')]
        selected = [row['dataset'] for row in page_steps]
        require(
            all(a != b for a, b in zip(selected, selected[1:], strict=False)),
            'every navigation actually changes the selected dataset',
        )
        require(
            all(
                row['direction'] == ('next' if '-next-' in row['name'] else 'previous')
                for row in page_steps
            ),
            'the actual navigation direction matches the requested control',
        )
        require(
            all(
                current['dataset'] - previous['dataset']
                == (1 if current['direction'] == 'next' else -1)
                for previous, current in zip(page_steps, page_steps[1:], strict=False)
            ),
            'Next and Previous move the actual dataset index in their respective directions',
        )
