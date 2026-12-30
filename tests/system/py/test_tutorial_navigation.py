"""Real Home entry, rendered callouts and user-driven written tutorial navigation."""

import json
import os
import re
from pathlib import Path

import pytest

from tests.fixtures.tutorial_cases import step_windows
from tests.fixtures.tutorial_cases.notebook_fit import environment, local_collection
from tests.integration.app.native_actor import NativeActor

ROOT = Path(__file__).resolve().parents[3]
TUTORIALS = ROOT / 'app/tutorials'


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
        f'each_step_shows_its_short_heading_and_tutorial_identity:{lesson}'
        for lesson in ('interface', 'lesson-2.1', 'lesson-3.2')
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
        for part in step_windows.tens_of_steps(SCRIPTS, lesson)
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
            or step_windows.field_measured_alone(lesson, index)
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
        for kind in ('appbar', 'main', 'sidebar', 'groups')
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


def actor_for_cases(request, tmp_path_factory, cases):
    selected = [
        'TutorialNavigation::test_' + item.callspec.params['case']
        for item in request.session.items
        if getattr(item, 'module', None) is request.module
        and item.originalname == 'test_written_tutorial_navigation'
    ]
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
        if step['target'].startswith('onlineLoad.')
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
        collection = local_collection(folder / 'collection')
        env['EDI_ONLINE_SOURCES'] = 'easydiffraction=' + collection.as_uri()
    with environment(env):
        actor = NativeActor(folder, 'tst_tutorial_navigation.qml', selected, **step_windows.TIME)
    try:
        yield actor
    finally:
        actor.close()


@pytest.fixture(scope='module')
def navigation_actor(request, tmp_path_factory):
    yield from actor_for_cases(request, tmp_path_factory, CASES)


@pytest.mark.parametrize('case', CASES)
def test_written_tutorial_navigation(case, navigation_actor):
    navigation_actor.run('TutorialNavigation::test_' + case)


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
