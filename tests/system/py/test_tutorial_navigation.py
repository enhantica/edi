"""Real Home entry, rendered callouts and user-driven written tutorial navigation."""

import json
import os
import re
from contextlib import ExitStack, contextmanager
from pathlib import Path

import pytest

from tests.fixtures.tutorial_cases import step_windows
from tests.fixtures.tutorial_cases.notebook_fit import environment, local_collection
from tests.integration.app.native_actor import NativeActor
from tests.system.py import test_required_tutorial_replays as replay_support
from tests.system.py.test_required_tutorial_replays import (
    REQUIRED,
    context_markers,
    markers,
    outcome,
    replays,
    stopped_at,
    walk_name,
)

pytestmark = pytest.mark.live_examples(
    'The lessons are walked on the example files they are written for.'
)
ROOT = Path(__file__).resolve().parents[3]
TUTORIALS = ROOT / 'app/tutorials'
replay_host = replay_support.replay_host
AUTHORED_GROUP_FIELDS = json.loads(
    Path(step_windows.__file__).with_name('authored_group_fields.json').read_text(encoding='utf-8')
)


def authored_steps(tutorial):
    # The script supplies the authored rows. The live controls supply the
    # independent expectations for navigation and placement.
    steps = list(tutorial.get('steps', []))
    if 'tour' in tutorial:
        pages = json.loads((TUTORIALS / tutorial['tour']).read_text())['pages']
        steps.extend({'page': page['page'], **card} for page in pages for card in page['steps'])
    return steps


SCRIPTS = [
    {**tutorial, 'steps': authored_steps(tutorial)}
    for tutorial in json.loads((TUTORIALS / 'manifest.json').read_text())['tutorials']
]
STEPS = next(tutorial['steps'] for tutorial in SCRIPTS if tutorial['id'] == 'interface')
LESSONS = [tutorial for tutorial in SCRIPTS if tutorial['id'].startswith('lesson-')]
CASES = [
    *[f'callout_vertical_margins_measure_visible_ink:{theme}' for theme in ('light', 'dark')],
    *[
        f'step_text_uses_unfolded_group_colour:{theme}-{place}'
        for theme in ('light', 'dark')
        for place in ('callout', 'status')
    ],
    'rightmost_strip_does_not_move_when_fit_status_appears',
    *[
        f'last_step_keeps_next_visible_and_disabled:{lesson}'
        for lesson in ('interface', 'lesson-2.1', 'lesson-3.2')
    ],
    *[
        f'project_name_next_preserves_input_then_targets_ok:{lesson}-{typed}'
        for lesson in ('lesson-2.1', 'lesson-3.2')
        for typed in ('empty', 'dew')
    ],
    *[
        f'each_step_shows_its_short_heading_and_tutorial_identity:{lesson}-{part}'
        for lesson in ('interface', 'lesson-2.1', 'lesson-3.2')
        for part in step_windows.parts_of_a_long_walk(SCRIPTS, lesson)
    ],
    # A whole lesson and back again takes minutes, so a row goes back over some of the steps.
    *[f'back_never_replays_an_already_satisfied_action:{p}' for p in step_windows.WAYS_BACK],
    'tour_next_runs_fit_before_results_pattern_and_correlations',
    'navigation_chevron_ink_is_centred:callout',
    'navigation_chevron_ink_is_centred:status',
    *[
        f'named_parameter_rows_survive_view_changes:{lesson}-{mode}'
        for lesson in ('lesson-3.3', 'lesson-3.5')
        for mode in (
            'all-ascending',
            'all-descending',
            'filtered-ascending',
            'filtered-descending',
        )
    ],
    'tour_groups_and_tabs_follow_live_layout_order',
    'pointer_directions_have_one_size_and_never_enter_the_target',
    *[
        f'last_step_choices_name_the_actual_project:{lesson}-{str(prior).lower()}-{action}'
        for lesson in ('interface', 'lesson-2.1', 'lesson-3.2')
        for prior in (False, True)
        for action in ('keep', 'return', 'stop')
    ],
    *[
        f'manual_project_name_preserves_the_callout_and_context:{lesson}'
        for lesson in ('lesson-2.1', 'lesson-3.2')
    ],
    *[
        f'each_step_fades_out_before_context_and_in_after_settling:{index + 1}-{step["target"]}'
        for (index, step) in enumerate(STEPS)
    ],
    *[
        f'scientific_lessons_begin_with_user_project_creation:{lesson}-{ending}'
        for lesson in ('lesson-2.1', 'lesson-3.2')
        for ending in ('stop', 'last')
    ],
    *[
        f'status_strip_stays_fixed_and_drives_the_same_tutorial:{lesson}-{part}'
        for lesson in ('interface', 'lesson-2.1', 'lesson-3.2')
        for part in step_windows.parts_of_a_long_walk(SCRIPTS, lesson)
    ],
    *[
        f'all_lesson_pointers_keep_one_size_and_touch_the_target:{lesson}'
        for lesson in ('interface', 'lesson-2.1', 'lesson-3.2')
    ],
    'tour_table_lifecycle_emits_no_qml_runtime_errors',
    *step_windows.tour_walks(SCRIPTS),
    'every_live_sidebar_group_has_a_tour_step',
    'analysis_order_and_every_filter_control_are_explained',
    'arrow_keys_navigate_and_escape_stops',
    'progress_is_at_the_step_title_right',
    'callout_is_one_opaque_curve_outline',
    'project_text_apply_is_explained_exactly_once',
    'disabled_tabs_have_exact_text_and_enabled_tabs_are_specific',
    'tutorial_filters_reuse_examples_component',
    'tutorial_search_filters_text_tags_and_counts',
    'tutorial_every_category_value_filters_rows_and_counts',
    *[
        f'tutorial_rows_reuse_examples_and_table_actions:{tutorial}-{fraction}'
        for tutorial in ('interface', 'lesson-2.1', 'lesson-3.2')
        for fraction in ('0.05', '0.5', '0.95')
    ],
    *[
        f'parameter_status_splits_only_measured_projects:{kind}'
        for kind in ('simulation', 'measured')
    ],
    *[
        f'real_action_advances_without_next:{action}'
        for action in ('create-experiment', 'automatic-background')
    ],
    *[
        f'explanation_waits_for_next:{tutorial}'
        for tutorial in ('interface', 'lesson-2.1', 'lesson-3.2')
    ],
    *[
        f'{case}:{lesson["id"]}-{index + 1}'
        for case in (
            'field_has_an_explicit_group_and_tab_predecessor',
            'field_pointer_aims_at_the_input_center',
        )
        for lesson in (SCRIPTS if case == 'field_pointer_aims_at_the_input_center' else LESSONS)
        for (index, step) in enumerate(lesson['steps'])
        if step['target']
        and not re.search(
            r'^(appBar|workflow|mainArea|statusBar|group|sideBar)\.|freeHeader$', step['target']
        )
        and (
            case != 'field_pointer_aims_at_the_input_center'
            or step_windows.field_measured_alone(lesson, index, walked=lesson['id'] in REQUIRED)
        )
    ],
    *[f'callout_{c}:{t}' for c in ('uses_amber', 'text_is_readable') for t in ('light', 'dark')],
    *[
        f'callout_is_next_to_its_named_control:{index + 1}-{step["target"]}@{width}x{height}'
        for width, height in ((1200, 800), (1440, 1000))
        for index, step in enumerate(STEPS)
        if step['target']
    ],
    *[
        f'{case}:{index + 1}-{step["target"]}'
        for case in (
            'pointer_faces_and_reaches_the_named_control',
            'elapsed_time_never_advances_the_tour',
            'tour_omits_expected_state_lines',
        )
        for (index, step) in enumerate(STEPS)
        if step['target']
    ],
    *[
        f'{case}:{tutorial}'
        for case in ('lesson_starts_without_a_state_hint',)
        for tutorial in ('lesson-2.1', 'lesson-3.2')
    ],
    *[
        f'every_page_tab_and_group_has_an_anchored_tour_step:{page}-{kind}'
        for page in ('project', 'structure', 'experiment', 'analysis', 'report')
        for kind in (
            'appbar',
            'main',
            'sidebar',
            'sidebar-in-depth',
            'groups',
            'groups-in-depth',
        )
    ],
    *[f'tour_preserves_the_set_aside_project:{e}' for e in ('stop', *range(1, 12))],
    'navigation_uses_icon_buttons_with_tooltips',
    'invisible_target_has_an_explained_panel_fallback',
    *[f'tour_visits_every_workflow_page:part-{part}' for part in (1, 2, 3, 4)],
    'next_advances_after_each_stated_state:interface',
]

CASES.extend(f'callout_text_is_readable:{theme}-footer' for theme in ('light', 'dark'))
# Qt executes functions in name order and data rows in their declaration order.
CASES.sort(key=lambda value: value.partition(':')[0])
ALL_CASES = CASES
SHARED_FIELD_LESSONS = ('lesson-6.3', 'lesson-6.4')


def analysis_field_case(case, lesson):
    kind, _, context = case.partition(':')
    if kind not in {
        'field_has_an_explicit_group_and_tab_predecessor',
        'field_pointer_aims_at_the_input_center',
    }:
        return False
    tutorial, _, index = context.rpartition('-')
    return (
        tutorial == lesson
        and next(entry for entry in LESSONS if entry['id'] == lesson)['steps'][int(index) - 1][
            'page'
        ]
        == 'analysis'
    )


CASES = [
    case
    for case in ALL_CASES
    if not any(analysis_field_case(case, lesson) for lesson in SHARED_FIELD_LESSONS)
]


def replayed_view_case(case):
    kind, _, context = case.partition(':')
    if kind not in {
        'field_has_an_explicit_group_and_tab_predecessor',
        'field_pointer_aims_at_the_input_center',
    }:
        return None
    lesson, _, number = context.rpartition('-')
    entry = next(item for item in SCRIPTS if item['id'] == lesson)
    position = int(number) - 1
    target = entry['steps'][position]['target']
    previous = entry['steps'][position - 1] if position > 0 else {}
    load_menu = previous.get('target', '').startswith(
        'experiments.loadData.'
    ) and 'menu:' + target in previous.get('check', '').split(';')
    # Use the authored path where a live fit, magnetic analysis or an earlier
    # workflow action has to create the very control we are about to inspect.
    target_paths = {
        'interface': r'^(measCalc\.points|correlations\.grid)$',
        'lesson-3.1': r'^experiments\.name\.1$',
        'lesson-3.5': r'^(correlations\.|parameters\.[^@]+@)',
        'lesson-3.14': r'^instrument_profile\.(storage_kappa|rise_alpha_1|decay_beta_0)$',
        'lesson-3.17': (
            r'^(background\.appendTerm|microstructure\.size_model\.0|experiments\.instrumentFile)$'
        ),
        'lesson-5.2': r'^(kSearch\.|chart\.(peaks|kVector)|magnetic\.)',
        'lesson-5.3': r'^magnetic\.',
        'lesson-5.5': (
            r'^(generated\.space_group_symop_magn_centering\.list|magneticSpaceGroup\.nameBns|'
            r'propagationVector\.vector\.0|parentSpaceGroup\.name)$'
        ),
        'lesson-6.1': r'^chart\.toolbar\.structureCurves$',
    }
    pattern = target_paths.get(lesson)
    sidebar_field = (
        kind == 'field_has_an_explicit_group_and_tab_predecessor'
        and target in AUTHORED_GROUP_FIELDS.get(lesson, ())
    )
    if (
        sidebar_field
        or (pattern and re.search(pattern, target))
        or load_menu
        or re.match(r'^(fit\.results\.(agreement|value\.)|experiments\.loadData\.)', target)
    ):
        return lesson, position + 1, kind, target
    return None


@pytest.fixture(scope='module')
def authored_view_receipts(request, tmp_path_factory):
    runner, env = request.getfixturevalue('replay_host')
    saved = {}

    def receipt(lesson):
        assert runner is not None, 'The placement replay requires the real Qt tutorial host'
        if lesson not in saved:
            folder = tmp_path_factory.mktemp('authored-placement')
            with replays(runner, [walk_name(lesson)], folder, env) as (program,):
                saved[lesson] = outcome(program)
            (folder / 'observation.log').write_text(saved[lesson].stdout, encoding='utf-8')
        return saved[lesson]

    return receipt


def check_replayed_view(receipt, row):
    lesson, number, kind, target = row
    run = receipt(lesson)
    reached = markers(run, 'TUTORIAL_REPLAY_STEP ', lesson)
    assert [step['target'] for step in reached if step['step'] == number] == [target], (
        'The authored path exposes exactly the named control after its preceding actions: '
        + stopped_at(run, lesson)
    )
    if kind == 'field_pointer_aims_at_the_input_center':
        magnetic_table = (
            lesson == 'lesson-5.5' and target == 'generated.space_group_symop_magn_centering.list'
        )
        marked_control = magnetic_table or lesson == 'lesson-3.5'
        if target.endswith('.list') and not magnetic_table:
            return
        measured = markers(run, 'TUTORIAL_FIELD_POINTER ', lesson)
        assert [
            step['target']
            for step in measured
            if step['step'] == number and (not marked_control or step.get('measured') is True)
        ] == [target], 'The same authored view measures the pointer at the reached control'
        return
    arrivals = [
        state
        for state in markers(run, 'TUTORIAL_SIDEBAR_ARRIVAL ', lesson)
        if state['step'] == number
    ]
    if target in AUTHORED_GROUP_FIELDS.get(lesson, ()):
        total = next(step['total'] for step in reached if step['step'] == number)
        routes = ['Next', 'Back', 'jump'] if number < total else ['Next', 'jump']
        assert [state['route'] for state in arrivals] == routes, (
            f'The authored Next arrival for {lesson} step {number} {target} is recorded '
            'before each later navigation route'
        )
        assert len({state['group'] for state in arrivals}) == 1, (
            f'Every route reaches the same sidebar group for {lesson} step {number} {target}'
        )
    authored = next(entry['steps'] for entry in SCRIPTS if entry['id'] == lesson)[number - 1]
    expected_tab = authored.get('tab')
    if arrivals:
        assert len({state['tab'] for state in arrivals}) == 1, (
            f'Every route selects the same live sidebar tab for {lesson} step {number} {target}'
        )
    for state in arrivals:
        assert state['open'] is True, (
            'The rendered field is in its open sidebar group on arrival: '
            f'{lesson} step {number} {state["group"]}'
        )
        if expected_tab:
            assert state['tab'] == expected_tab, (
                f'{lesson} step {number} {target} selects its authored {expected_tab} tab '
                f'on {state["route"]}'
            )


# The controls with an input of their own. The pointer to each of them must be measured. A card on
# a whole table points at the table, which has many. The options of a data load are tick boxes.
INPUTS = re.compile(
    r'^(?!.*\.list$)('
    r'(atomSite(?!\.(typeSymbol|wyckoffText))|atomSite(Adp|Moment)|absorption|background'
    r'|cell|excludedRegion|extinction|instrument|instrument_profile|linkedStructure|magneticSpaceGroup'
    r'|microstructure|peak_profile|propagationVector|scatteringSource'
    r'|spaceGroup(?!\.magneticAnalysis))\.'
    r'|(alias\.(id|parameter)|constraint\.(id|expression)|experiments\.name'
    r'|structures\.name|report\.path)\.'
    r'|parameters\.value@'
    r'|(background_estimate\.n_points|examples\.search|fittingMode\.type|project\.title'
    r'|parameters\.(category|datablock|nameFilter|variability))$'
    r')'
)


def check_pointer_row(case, output):
    """A pointer row says what it measured: one that found no input cannot pass for a field."""
    if not case.startswith('field_pointer_aims_at_the_input_center:'):
        return
    label = 'TUTORIAL_FIELD_POINTER '
    rows = [json.loads(line.partition(label)[2]) for line in output.splitlines() if label in line]
    assert len(rows) == 1, f'The pointer row says once what it measured: {case}'
    assert rows[0]['measured'] or rows[0]['nothing'], (
        f'A pointer row without a measurement names the reason: {case}'
    )
    assert rows[0]['measured'] or not INPUTS.search(rows[0]['target']), (
        f'The pointer to an input field is measured: {case}: {rows[0]["nothing"]}'
    )


def selected_rows(request):
    return [
        item.callspec.params['case']
        for item in request.session.items
        if getattr(item, 'module', None) is request.module
        and item.originalname == 'test_written_tutorial_navigation'
    ]


def actor_for_cases(request, tmp_path_factory, cases, selected_cases=None, shared_collection=None):
    if selected_cases is None:
        selected_cases = selected_rows(request)
    selected = ['TutorialNavigation::test_' + case for case in selected_cases]
    order = {'TutorialNavigation::test_' + case: index for index, case in enumerate(cases)}
    assert selected == sorted(selected, key=order.__getitem__), (
        'Tutorial rows follow Qt function and declared data order; explicit node lists must '
        'preserve that order so each pytest row drives its own native input'
    )
    folder = tmp_path_factory.mktemp('tutorial-navigation')
    env = {}
    online_steps = {
        f'{lesson["id"]}-{index + 1}'
        for lesson in SCRIPTS
        for index, step in enumerate(lesson['steps'])
        if step['target'].startswith(('onlineLoad.', 'dataLoad.'))
    }
    if any(':lesson-7.' in selection for selection in selected):
        if os.name == 'nt':
            offline_provider = folder / 'offline-provider.cmd'
            offline_provider.write_text('@exit /b 1\n', encoding='utf-8')
        else:
            offline_provider = folder / 'offline-provider'
            offline_provider.write_text('#!/bin/sh\nexit 1\n', encoding='utf-8')
            offline_provider.chmod(0o700)
        env['EDI_CLAUDE_DEVELOPMENT_EXECUTABLE'] = str(offline_provider)
    if any(
        selection.rsplit(':', 1)[-1] in online_steps
        or ':lesson-3.12-' in selection
        or selection.endswith(
            'test_all_lesson_pointers_keep_one_size_and_touch_the_target:lesson-3.2'
        )
        for selection in selected
    ):
        collection = shared_collection if shared_collection is not None else folder / 'collection'
        if not collection.exists():
            local_collection(collection, fixed=False)
        env['EDI_ONLINE_SOURCES'] = 'easydiffraction=' + collection.as_uri()
    with environment(env):
        actor = NativeActor(folder, 'tst_tutorial_navigation.qml', selected, **step_windows.TIME)
    try:
        yield actor
    finally:
        actor.close()


@pytest.fixture(scope='module')
def navigation_actor(request, tmp_path_factory):
    # A native actor waits a bounded time for the next selected row. Close it
    # at each boundary before a different host walks a complete authored path.
    batches, current = {}, []
    for case in selected_rows(request):
        if replayed_view_case(case):
            current = []
        else:
            current.append(case)
            batches[case] = current
    collection = tmp_path_factory.mktemp('tutorial-placement-sources') / 'collection'
    actor = None
    with ExitStack() as active:

        def run(case):
            nonlocal actor
            batch = batches[case]
            if actor is None:
                actor = active.enter_context(
                    contextmanager(actor_for_cases)(
                        request, tmp_path_factory, ALL_CASES, batch, collection
                    )
                )
            try:
                check_pointer_row(case, actor.run('TutorialNavigation::test_' + case))
            finally:
                if case == batch[-1]:
                    active.close()
                    actor = None

        yield run


@pytest.mark.parametrize('case', CASES)
def test_written_tutorial_navigation(case, navigation_actor, request):
    path = replayed_view_case(case)
    if path:
        check_replayed_view(request.getfixturevalue('authored_view_receipts'), path)
    else:
        navigation_actor(case)


@pytest.mark.parametrize(
    'check',
    [
        'field_has_an_explicit_group_and_tab_predecessor',
        'field_pointer_aims_at_the_input_center',
        'status_strip_stays_fixed_and_drives_the_same_tutorial',
    ],
)
def test_every_row_of_a_split_check_is_played_once(check, replay_host, tmp_path):
    """No row is lost when a lesson grows: each has one of the three places that play rows."""
    runner, env = replay_host
    assert runner is not None, 'The rows of a check come from the real Qt tutorial host'
    teller = 'TutorialNavigation::test_rows_split_between_two_tiers_exist:' + check
    with replays(runner, [teller], tmp_path, env) as (program,):
        run = outcome(program)
    context = f'::test_rows_split_between_two_tiers_exist({check})'
    told = context_markers(run, 'TUTORIAL_ROWS ', context)
    assert len(told) == 1, 'The app test tells its own rows once: ' + run.stdout[-2000:]
    # Alone in the system tests; alone in the app tests (qt_tier.py); or, for a pointer in a
    # window that earlier steps opened, in the walk of its whole lesson, which measures it there
    # (test_each_tutorial_is_walked_to_its_end_past_every_current_target).
    system = [case.partition(':')[2] for case in ALL_CASES if case.startswith(check + ':')]
    app = step_windows.APP_ROWS['test_' + check]
    walked = []
    if check == 'field_pointer_aims_at_the_input_center':
        walked = [
            f'{entry["id"]}-{index + 1}'
            for entry in SCRIPTS
            if entry['id'] in REQUIRED
            for index in step_windows.needs_the_walk(entry['steps'])
        ]
        walked = [row for row in walked if row in told[0]['tags']]
    assert sorted([*system, *app, *walked]) == sorted(told[0]['tags']), (
        f'Every row of {check} is played in exactly one place. Name a new row that only the app '
        'tests can play in short_walks.json.'
    )


@pytest.mark.parametrize('tutorial', ['lesson-2.1', 'lesson-3.2'])
def test_each_page_transition_has_an_explicit_app_bar_predecessor(tutorial):
    # Class: an implicit page switch hides the result before the learner can see it.
    steps = next(lesson['steps'] for lesson in LESSONS if lesson['id'] == tutorial)
    transitions = 0
    for previous, current in zip(steps, steps[1:], strict=False):
        if current['page'] == previous['page']:
            continue
        transitions += 1
        home_entry = (
            previous['page'] == 'home'
            and previous['target'] == 'home.start'
            and current['page'] == 'project'
        )
        assert home_entry or previous['target'] == 'appBar.tab.' + current['page'], (
            'Home Start enters Project; every later page change has a visible destination '
            'app-bar action: ' + tutorial + ': ' + previous['target'] + ' -> ' + current['page']
        )
    assert transitions > 0, 'Each scientific lesson exercises actual changes between app pages'
