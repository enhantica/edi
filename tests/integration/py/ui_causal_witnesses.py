"""Require causal native observations rather than successful driver labels."""

import json
from collections import defaultdict
from pathlib import Path

SHOWN = ('shown-before', 'show', 'shown-after')


def need(value, explanation):
    assert value, 'Native UI evidence must prove the causal requirement: ' + explanation


def rows(trace, event):
    return [r for r in trace if r['event'] == event]


def unique(trace, event, **keys):
    found = [r for r in rows(trace, event) if all(r.get(k) == v for k, v in keys.items())]
    need(len(found) == 1, 'one native event per operation: ' + event)
    return found[0]


def gui_thread(trace):
    identity = unique(trace, 'clock').get('gui_thread')
    need(
        (type(identity) is int and identity > 0)
        or (isinstance(identity, str) and bool(identity.strip())),
        'a nonempty native GUI thread identity is required',
    )
    return identity


def exclusions(trace, spans):
    gui_thread(trace)
    callbacks = rows(trace, 'measurement-enter')
    need(
        len(callbacks) == len(rows(trace, 'measurement-leave')) == len(spans),
        'each excluded span has one actual measurement callback',
    )
    measurement_events = {'tool-begin', 'tool-end', 'measurement-enter', 'measurement-leave'}
    for start, stop, identity in spans:
        enter = unique(trace, 'measurement-enter', id=identity)
        leave = unique(trace, 'measurement-leave', id=identity)
        need(
            enter['callback']
            in {'QQuickWindow::grabWindow', 'compare-images', 'DemoDriver::find'},
            'only driver grab, comparison and control lookup callbacks are excluded',
        )
        need(
            enter['callback'] == leave['callback']
            and enter['thread'] == leave['thread']
            and enter['thread'] == gui_thread(trace),
            'callback ownership is GUI-local',
        )
        need(
            enter['t_ms'] == start and leave['t_ms'] == stop,
            'markers exactly delimit callback entry and return',
        )
        need(
            not any(
                r['event'] not in measurement_events
                and (r.get('thread') or enter['thread']) == enter['thread']
                and start < r['t_ms'] < stop
                for r in trace
            ),
            'application and reentrant work cannot occur inside a measurement exclusion',
        )


def block_interval(trace, ticks, spans):
    owner = gui_thread(trace)
    start, stop = unique(trace, 'block-begin'), unique(trace, 'block-end')
    need(
        start.get('thread') == stop.get('thread') == owner,
        'the control block belongs to the identified GUI owner',
    )
    covering = [
        (a, b)
        for a, b in zip(ticks, ticks[1:], strict=False)
        if a <= start['t_ms'] < stop['t_ms'] <= b
    ]
    need(len(covering) == 1, 'a real GUI block suppresses ticks until its recovery')
    a, b = covering[0]
    need(b <= unique(trace, 'complete')['t_ms'], 'measurement continues through control recovery')
    excluded = sum(max(0, min(b, y) - max(a, x)) for x, y, _ in spans)
    need(b - a - excluded - 10 > 100, 'the control block itself causes the violating interval')


def actions(trace, scenario, steps, *, enforce_pace=True):
    begin, complete = unique(trace, 'begin'), unique(trace, 'complete')
    issued = rows(trace, 'action')
    need(
        [r['name'] for r in issued] == steps, 'every requested action is actually issued in order'
    )
    need(len({r['request'] for r in issued}) == len(issued), 'action identities are unique')
    previous = {}
    for action in issued:
        state = unique(trace, 'state', request=action['request'])
        step = unique(trace, 'step', request=action['request'])
        need(
            begin['t_ms'] <= action['t_ms'] <= state['t_ms'] <= step['t_ms'] <= complete['t_ms'],
            'state follows input issuance before its completion label',
        )
        need(
            all(
                begin['t_ms'] <= r['t_ms'] <= complete['t_ms']
                for r in trace
                if r['event'] in {'presented', 'render', 'frame'}
                and r.get('request') == action['request']
            ),
            'the measured interval contains requested presentation and rendered completion',
        )
        transition_completion(trace, scenario, action, state)
        need(
            state['input'] == unique(trace, 'input')['identity'],
            'each action observes the loaded scenario input',
        )
        if scenario == 'e58-series':
            busy = action['name'] in {'fit-start', 'fit-running'}
            need(
                state['fitting'] is busy,
                'series actions observe actual running and completed states',
            )
            # The start signal can precede resetting the previous progress counter.
            if action['name'] != 'fit-start':
                need(
                    state['completed'] < 100 if busy else state['completed'] == 100,
                    'the active and finished states witness the entire one hundred point fit',
                )
        if scenario == 'e58-pages':
            need(
                state['page'] == action['name'].removeprefix('page-'),
                'page navigation reaches its requested page',
            )
        if scenario in {'e58-banks', 'e58-pattern'}:
            page, direction, _ = action['name'].split('-')
            need(
                state['page'] == page and state['tab'] == 'pattern',
                'navigation uses the actual requested page and tab',
            )
            delta = 1 if direction == 'next' else -1
            need(
                state['selection'] - action['before_selection'] == delta,
                'actual bank or dataset selection moves with the requested input',
            )
            if page in previous:
                need(
                    action['before_selection'] == previous[page]['selection'],
                    'successive inputs follow the observed selection',
                )
            previous[page] = state
    if scenario == 'e58-pattern':
        for page in ('experiment', 'analysis'):
            series = [r for r in issued if r['name'].startswith(page + '-')]
            intervals = [b['t_ms'] - a['t_ms'] for a, b in zip(series, series[1:], strict=False)]
            need(all(gap > 0 for gap in intervals), 'Pattern input issuance times increase')
            if enforce_pace:
                need(
                    all(gap <= 110 for gap in intervals),
                    'rapid navigation uses the 100 ms schedule plus at most one tick of jitter',
                )


def transition_completion(trace, scenario, action, state):
    token = state.get('transition')
    need(isinstance(token, str) and bool(token.strip()), 'native transition identity is required')
    publication = unique(trace, 'transition-publication', transition=token)
    rendered = unique(trace, 'render', frame=publication['frame'])
    need(
        publication['input'] == state['input'] and token in rendered.get('transitions', []),
        'the selected native transition is published and present in the actual rendered frame',
    )
    displayed_state(rendered, scenario, state)
    begin, end = unique(trace, 'begin'), unique(trace, 'complete')
    need(
        begin['t_ms']
        <= action['t_ms']
        <= state['t_ms']
        <= publication['t_ms']
        <= rendered['t_ms']
        <= end['t_ms'],
        'measurement remains open through required transition publication and rendering',
    )
    if scenario == 'e58-series':
        need(
            bool(state.get('run')) and publication.get('run') == state['run'],
            'series transition belongs to the actual fit run',
        )
        if action['name'] == 'end-settled':
            series_completion(trace, state, rendered)


def displayed_state(rendered, scenario, state):
    fields = {
        'e58-pages': ('input', 'page', 'tab'),
        'e58-banks': ('input', 'page', 'tab', 'selection'),
        'e58-tabs': ('input', 'page', 'tab', 'sidebar_tab'),
    }
    if scenario not in fields:
        return
    displayed = rendered.get('displayed', {})
    need(isinstance(displayed, dict), 'rendered native state is an object snapshot')
    need(
        all(field in displayed and displayed[field] == state[field] for field in fields[scenario]),
        'completion matches native state; incompatible targets cannot share a frame',
    )


def series_completion(trace, state, rendered):
    completion = unique(trace, 'fit-completion')
    fit_render = unique(trace, 'fit-completion-render')
    index = unique(trace, 'results-index-publication')
    index_keys = ('attempt', 'index_end', 'view_request')
    fit_keys = (*index_keys, 'dataset')
    need(
        all(type(completion.get(key)) is int and completion[key] > 0 for key in index_keys)
        and type(completion.get('dataset')) is int
        and completion['dataset'] >= 0,
        'the completed fit identifies its attempt, results index, view request and dataset',
    )
    need(
        all(index.get(key) == completion[key] for key in index_keys)
        and all(fit_render.get(key) == completion[key] for key in fit_keys),
        'the completed fit joins its published results index and rendered dataset',
    )
    need(
        index['completed'] == completion['completed'] == fit_render['completed'] == 100
        and fit_render.get('run') == state['run'],
        'the final transition belongs to the completed hundred-point run',
    )
    swap = unique(trace, 'render', frame=fit_render['frame'])
    scene = swap.get('fit_completion', {})
    need(
        all(scene.get(key) == fit_render[key] for key in (*fit_keys, 'run', 'frame'))
        and fit_render.get('input') == state['input']
        and bool(fit_render.get('data_identity'))
        and bool(fit_render.get('buffer_identity')),
        'the final Pattern swap contains rendered data from the same fit and input',
    )
    begin, end = unique(trace, 'begin'), unique(trace, 'complete')
    need(
        begin['t_ms']
        <= index['t_ms']
        <= completion['t_ms']
        <= fit_render['t_ms']
        == swap['t_ms']
        <= rendered['t_ms']
        <= end['t_ms'],
        'measurement contains index publication and the actual final Pattern swap',
    )


def view_contract():
    return json.loads(
        (Path(__file__).parents[2] / 'fixtures/ui_responsiveness/contract.json').read_text()
    )


def view_types():
    return {v: k for k, v in view_contract()['views'].items()}


def hidden_input_history(start, end, changes, invalidations, before, after):
    view = start['view']
    generation, digest = start.get('input_generation'), start.get('input_hash')
    need(
        type(generation) is int and generation >= 0 and isinstance(digest, str) and bool(digest),
        'each hidden input history starts at a sampled native model: ' + view,
    )
    need(
        len(changes) == len(invalidations),
        'each actual change to a hidden view input has one invalidation: ' + view,
    )
    for change, invalidation in zip(changes, invalidations, strict=True):
        next_generation, next_digest = change.get('generation'), change.get('after_hash')
        need(
            type(next_generation) is int
            and next_generation > generation
            and change.get('before_hash') == digest
            and isinstance(next_digest, str)
            and bool(next_digest)
            and next_digest != digest
            and before < change['t_ms'] <= invalidation['t_ms'] < after,
            'hidden input changes are distinct and ordered within the hidden interval: ' + view,
        )
        need(
            invalidation.get('generation') == next_generation
            and invalidation.get('after_hash') == next_digest,
            'the invalidation identifies the changed bytes of this view input: ' + view,
        )
        generation, digest = next_generation, next_digest
    need(
        end.get('input_generation') == generation and end.get('input_hash') == digest,
        'the hidden input history reaches the independently sampled end state: ' + view,
    )


def view_input_events(trace, population):
    by_event = {}
    for event in ('input-change', 'invalidate'):
        grouped = defaultdict(list)
        for row in rows(trace, event):
            need(row.get('view') in population, 'input events name an initialized native view')
            grouped[row['view']].append(row)
        by_event[event] = grouped
    return by_event


def lifecycle(trace, kinds):
    hierarchy = unique(trace, 'hierarchy')
    population = {
        r['view']: r
        for r in hierarchy['objects']
        if r['type'] in view_types() and r['initialized']
    }
    registered = {r['view']: r for r in unique(trace, 'census')['views']}
    need(
        population.keys() == registered.keys(),
        'native hierarchy and registered counters cover identical initialized instances',
    )
    need(
        hierarchy['active_page'] == 'analysis' and hierarchy['active_tab'] == 'pattern',
        'hidden observation runs with Analysis Pattern active',
    )
    before, after = unique(trace, 'hidden-before'), unique(trace, 'hidden-after')
    ends = {r['view']: r for r in after['views']}
    changes = rows(trace, 'data-change')
    need(
        len({r['generation'] for r in changes}) == len(changes) >= 3,
        'real data generations change distinctly',
    )
    need(
        all(r['before_hash'] != r['after_hash'] for r in changes),
        'data-change witnesses observe changed model bytes',
    )
    need(
        all(
            a['after_hash'] == b['before_hash'] for a, b in zip(changes, changes[1:], strict=False)
        ),
        'observed changes form a continuous model history',
    )
    by_event = view_input_events(trace, population)
    hidden_kinds = set()
    for snapshot in before['views']:
        view = snapshot['view']
        native = population[view]
        effective = (
            native['page'] == 'analysis'
            and native['tab'] in {'pattern', 'sidebar'}
            and all(native['ancestors_shown'])
        )
        need(
            snapshot['shown'] == effective and view_types()[native['type']] == snapshot['kind'],
            'counter visibility follows the actual enclosing page and tab chain',
        )
        if effective:
            continue
        hidden_kinds.add(snapshot['kind'])
        hidden_input_history(
            snapshot,
            ends[view],
            by_event['input-change'][view],
            by_event['invalidate'][view],
            before['t_ms'],
            after['t_ms'],
        )
        # A view this project gives no tab for (a crystal's chart of a powder scan) is never shown.
        if registered[view].get('reachable', True) is False:
            need(
                not any(r['view'] == view for name in SHOWN for r in rows(trace, name)),
                'a view without a tab is never shown: ' + view,
            )
            continue
        show = unique(trace, 'shown-before', view=view)
        caught = unique(trace, 'shown-after', view=view)
        need(
            after['t_ms'] < show['t_ms'] < caught['t_ms'],
            'show and catch-up follow the entire hidden interval',
        )
        need(
            (show['refreshes'], show['uploads'])
            == (ends[view]['refreshes'], ends[view]['uploads']),
            'hidden counters cannot rise before showing',
        )
        need(
            caught.get('shown_input_hash') == ends[view]['input_hash']
            and caught.get('wanted_generation') == ends[view]['input_generation'],
            'show consumes the newest actual input of this view: ' + view,
        )
    need(set(kinds) <= hidden_kinds, 'every claimed data-view kind has a hidden instance')
    created = rows(trace, 'lazy-created')
    need(
        created and all(r['view'] in population and r['t_ms'] < before['t_ms'] for r in created),
        'previously lazy instances are created before the observed hidden lifecycle',
    )
    need(
        any(r['view'] not in {c['view'] for c in created} for r in population.values()),
        'retained instances are exercised as well as lazy instances',
    )


def work_key(row):
    return tuple(row[k] for k in ('view', 'builder', 'generation'))


def delivery(trace):
    gui_thread(trace)
    contract = view_contract()
    requests = {work_key(r): r for r in rows(trace, 'request')}
    need(len(requests) == len(rows(trace, 'request')), 'requests have distinct causal identities')
    # Before: twelve builders, nine of which the app never had. After: the two that a series always
    # asks for; the pattern's own read is left out while the fit brings the pattern it just fitted.
    asked = {r['builder'] for r in requests.values()}
    known = set(contract['builders']) | set(contract['optional_builders'])
    need(
        set(contract['builders']) <= asked <= known,
        'all known data-sized builders are exercised',
    )
    for name in ('build', 'built', 'deliver', 'discard', 'cancel', 'supersede', 'result-arrival'):
        need(
            all(work_key(r) in requests for r in rows(trace, name)),
            'every causal work event names a real request',
        )
    relations = {}
    for relation in rows(trace, 'supersede'):
        key = work_key(relation)
        replacement = (*key[:2], relation['replacement'])
        need(
            key not in relations and replacement in requests and key[2] < replacement[2],
            'supersession connects distinct real ordered generations',
        )
        need(
            requests[key]['t_ms'] < relation['t_ms'] == requests[replacement]['t_ms'],
            'supersession occurs when the replacement is requested',
        )
        relations[key] = replacement
    need(
        {key[1] for key in relations} >= set(contract['superseded_builders']),
        'the builder that a series asks again exercises supersession',
    )
    for key, request in requests.items():
        execution(trace, request, key in relations)
    snapshots(trace, requests, relations)
    late = []
    for key, replacement in relations.items():
        arrivals = [r for r in rows(trace, 'result-arrival') if work_key(r) == key]
        newer = [r for r in rows(trace, 'built') if work_key(r) == replacement]
        if arrivals and newer and arrivals[0]['t_ms'] > newer[0]['t_ms']:
            late.append(key)
    need(bool(late), 'a controlled stale arrival after replacement completion exercises rejection')
    edits = [r for r in rows(trace, 'model-change') if r['incremental']]
    need(bool(edits), 'real incremental changes are exercised')
    for edit in edits:
        need(
            edit['operation'] in {'dataChanged', 'insert', 'remove'}
            and 0 <= edit['first'] <= edit['last'] < edit['rows'],
            'incremental edits retain valid bounds without model reset',
        )
        need(
            [edit['first'], edit['last']] == edit['changed_range'],
            'every range matches the actual change including full and one-row models',
        )
    need(
        any(r['last'] - r['first'] + 1 < r['rows'] for r in edits),
        'a partial edit witnesses strict subrange invalidation',
    )


def execution(trace, request, stale):
    gui_thread(trace)
    key = work_key(request)
    records = {
        name: [r for r in rows(trace, name) if work_key(r) == key]
        for name in ('build', 'built', 'cancel', 'discard', 'deliver', 'result-arrival')
    }
    if not records['build']:
        need(
            stale and len(records['cancel']) == 1,
            'a superseded queued request can cancel before execution',
        )
        need(
            not any(records[n] for n in ('built', 'discard', 'deliver', 'result-arrival')),
            'queued cancellation does not fabricate execution or output',
        )
        replacement = unique(trace, 'supersede', view=key[0], builder=key[1], generation=key[2])
        need(
            records['cancel'][0]['t_ms'] >= replacement['t_ms'],
            'queued cancellation follows supersession',
        )
        return
    need(
        len(records['build']) == len(records['built']) == 1,
        'executed work has exactly one start and completion',
    )
    start, done = records['build'][0], records['built'][0]
    gui = gui_thread(trace)
    need(request['t_ms'] <= start['t_ms'] < done['t_ms'], 'execution follows its actual request')
    need(
        bool(start['thread']) and start['thread'] == done['thread'] != gui,
        'data-sized work executes off the GUI thread',
    )
    if stale:
        need(
            len(records['discard']) == len(records['result-arrival']) == 1
            and not records['deliver'],
            'stale results are observed arriving and rejected before view delivery',
        )
        relation = unique(trace, 'supersede', view=key[0], builder=key[1], generation=key[2])
        need(
            done['t_ms'] <= records['result-arrival'][0]['t_ms'] <= records['discard'][0]['t_ms']
            and relation['t_ms'] <= records['discard'][0]['t_ms'],
            'stale rejection follows real completion, arrival and supersession',
        )
    else:
        need(
            len(records['deliver']) == 1 and not records['discard'] and not records['cancel'],
            'current completed work delivers exactly once',
        )
        need(done['t_ms'] <= records['deliver'][0]['t_ms'], 'delivery follows completed execution')


def reached_a_sliding_tab(trace, key, delivered, swapped):
    """Whether a view just opened had the output in time and only its tab was still moving.

    A view counts as drawn once its tab stands still. Before: that wait counted against the 100 ms.
    After: the output is in a frame within them, and the view is drawn as soon as the tab stands.
    """
    slide = view_contract()['tab_slide_ms']
    frames = [
        r
        for r in rows(trace, 'view-render')
        if r['view'] == key[0] and r.get('generation') == key[2] and r.get('dirty') is False
    ]
    stands = [
        r['t_ms']
        for r in rows(trace, 'show')
        if r['view'] == key[0] and delivered < r['t_ms'] <= swapped
    ]
    return (
        bool(frames)
        and len(stands) == 1
        and frames[0]['drawn'] is False
        and delivered <= frames[0]['t_ms'] <= delivered + 100
        and swapped <= min(stands[0], delivered + slide) + 100
    )


def snapshots(trace, requests, relations):
    owner = gui_thread(trace)
    consumed = set()
    swaps = rows(trace, 'swap')
    need(bool(swaps), 'current builder outputs reach a rendered snapshot')
    identities = [(r['view'], r['frame']) for r in swaps]
    need(len(identities) == len(set(identities)), 'each view swaps at most once per actual frame')
    for swap in swaps:
        render = unique(trace, 'render', frame=swap['frame'])
        need(
            swap['t_ms'] == render['t_ms'] and swap.get('thread') == owner,
            'view swaps bind the actual render clock and GUI owner',
        )
        sources = swap.get('sources', [swap])
        need(bool(sources), 'a view snapshot names its actual contributing builder outputs')
        for source in sources:
            key = work_key(source)
            need(
                key in requests
                and key not in relations
                and key not in consumed
                and key[0] == swap['view'],
                'only current output contributes once to its target view',
            )
            need(
                not any(
                    other[:2] == key[:2] and other[2] > key[2] and r['t_ms'] <= swap['t_ms']
                    for other, r in requests.items()
                ),
                'no superseded generation can reach a view even without a supersede label',
            )
            output = unique(trace, 'deliver', view=key[0], builder=key[1], generation=key[2])
            need(
                output['t_ms'] <= swap['t_ms']
                and (
                    swap['t_ms'] <= output['t_ms'] + 100
                    or reached_a_sliding_tab(trace, key, output['t_ms'], swap['t_ms'])
                ),
                'a shown completed output reaches its view within the coalescing bound',
            )
            consumed.add(key)
    need(
        consumed == set(requests) - set(relations),
        'every current builder output contributes to a final view snapshot',
    )


def rendered_navigation(trace, navigations):
    frames = defaultdict(list)
    for frame in rows(trace, 'frame'):
        frames[frame['request'], frame['phase']].append(frame)
    renders = rows(trace, 'render')
    actions = [unique(trace, 'action', request=step['request']) for step in navigations]
    input_identity = unique(trace, 'input')['identity']
    for i, (step, action) in enumerate(zip(navigations, actions, strict=True)):
        request = step['request']
        state = unique(trace, 'state', request=request)
        need(
            state['input'] == input_identity and state['selection'] == step['dataset'],
            'the rendered request uses the actual selected dataset and loaded input',
        )
        page = step['name'].split('-', 1)[0]
        following = next(
            (
                r
                for r in renders
                if r['t_ms'] >= action['t_ms']
                and (r.get('request') == request or shows_selection(r, page, step['dataset']))
            ),
            None,
        )
        first_rows = frames.pop((request, 'first'), [])
        settled_rows = frames.pop((request, 'settled'), [])
        ends_burst = step['name'].endswith('-9')
        if not first_rows and not ends_burst and state.get('superseded') is True:
            need(
                i + 1 < len(actions)
                and (following is None or actions[i + 1]['t_ms'] <= following['t_ms']),
                'a superseded press is replaced before the first actual swap',
            )
            need(
                not settled_rows and not any(r.get('request') == request for r in renders),
                'a superseded press claims no swapped frame',
            )
            continue
        need(len(first_rows) == 1, 'each swapped request has exactly one first frame')
        need(len(settled_rows) <= 1, 'each request has at most one settled frame')
        if ends_burst:
            need(bool(settled_rows), 'the last press of each burst renders the selected data')
        first = first_rows[0]
        need(
            following is not None and first['frame'] == following['frame'],
            'the first swap showing the requested selection carries its first frame',
        )
        for frame in (*first_rows, *settled_rows):
            swap = unique(trace, 'render', frame=frame['frame'])
            need(
                frame['t_ms'] == swap['t_ms'] and swap.get('request') == request,
                'geometry observations bind synchronized and swapped frames for this request',
            )
            need(
                frame['dataset'] == step['dataset']
                and shows_selection(swap, page, step['dataset']),
                'the swapped frame shows the requested dataset',
            )
            need(
                set(frame['visible']) == set(frame['geometry']) and all(frame['visible'].values()),
                'every required positive-size pane and axis is effectively shown',
            )
        settled = settled_rows[0] if settled_rows else None
        if settled is not None:
            settled_navigation(trace, step, action, state, first, settled)
        yield first, settled
    need(not frames, 'all first and settled frame observations belong to measured navigations')


def shows_selection(render, page, dataset):
    displayed = render.get('displayed', {})
    return (displayed.get('page'), displayed.get('tab'), displayed.get('selection')) == (
        page,
        'pattern',
        dataset,
    )


def settled_navigation(trace, step, action, state, first, settled):
    publication = unique(trace, 'presented', request=step['request'])
    displayed = unique(trace, 'render', frame=settled['frame'])
    need(
        bool(state.get('data_identity'))
        and bool(state['input'])
        and all(
            r['input'] == state['input'] and r['data_identity'] == state['data_identity']
            for r in (publication, displayed)
        ),
        'rendered pattern content and project identity match native selection',
    )
    need(
        displayed['generation'] >= publication['generation']
        and displayed['dataset'] == step['dataset'],
        'settled render contains the requested published data',
    )
    need(
        publication['dataset'] == step['dataset'] and publication['t_ms'] >= action['t_ms'],
        'settling follows presentation of the requested actual dataset',
    )
    need(
        settled['frame'] != first['frame']
        and settled['t_ms'] >= max(first['t_ms'], publication['t_ms'])
        and settled['generation'] == displayed['generation'],
        'settled geometry belongs to the later rendered new-data generation',
    )
    upload = settled.get('upload_identity')
    need(
        bool(upload)
        and upload == settled.get('buffer_identity')
        and upload == displayed.get('upload_identity') == displayed.get('buffer_identity'),
        'the settled geometry and swapped scene refer to the same uploaded Pattern buffers',
    )
    if displayed['generation'] == publication['generation']:
        need(
            upload == publication.get('upload_identity'), 'a generation keeps its upload identity'
        )
