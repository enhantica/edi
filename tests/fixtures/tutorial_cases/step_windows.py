"""Which steps of a lesson a test can open alone, read from the lesson's own record."""

import json
import re
from pathlib import Path

# What a step's check says it opens, and what closes it again. The fit opens its results window.
OPENS = (
    'creating',
    'menu:',
    'free-menu',
    'web-dialog:',
    'load-options:',
    'shown:',
    'open:kSearch',
    'open:preferences',
    'fit-done',
    'results-open',
)
CLOSES = (
    'menu-closed:',
    'free-choice:',
    'web-row:',
    'magnetic-group:',
    'results-closed',
    'hidden:',
    'opened',
    'project',
    'rows:',
    'page:',
)


def behind_an_opened_window(steps):
    """The steps whose control lives in a menu, window or panel that an earlier step opened."""
    behind, open_windows = set(), 0
    for index, step in enumerate(steps):
        if open_windows:
            behind.add(index)
        for check in (step.get('check') or '').split(';'):
            if check.startswith(OPENS):
                # A choice in an open menu opens its own window in the menu's place.
                open_windows += not (
                    open_windows and check.startswith(('web-dialog:', 'load-options:'))
                )
            elif check.startswith(CLOSES):
                open_windows = 0 if check.startswith('page:') else max(0, open_windows - 1)
    return behind


# The windows a step's row opens for itself (discoverStepControl in tst_tutorial_navigation.qml).
OPENED_ALONE = re.compile(r'^(dataLoad\.|fit\.results\.(ok|list)$|parameters\.freeHeader\.)')
# Targets that are no input field: a page, tab, group, table or the status bar.
NO_FIELD = re.compile(
    r'^(appBar|workflow|mainArea|statusBar|group|sideBar)\.|(\.list|freeHeader)$|^$'
)
# Text and choice fields of those windows, whose pointer must be measured at the input itself.
FIELD = re.compile(r'(^onlineLoad\.field\..*|\.(name|source|address|radiationProbe))$')
# The choices of a new structure's or experiment's type: the pointer is measured at the group.
CHOICES = re.compile(r'\.createDialog\.type$')
# Buttons, which have no input field to point at.
BUTTONS = re.compile(r'\.(create|append|estimate|clearFilters|apply)$')


def needs_the_walk(steps):
    """The steps only the walk of the whole lesson can measure: earlier steps open their window."""
    return {
        index
        for index in behind_an_opened_window(steps)
        if not OPENED_ALONE.search(steps[index]['target'])
    }


def field_measured_alone(lesson, index, *, walked=True):
    """Whether the step's field is measured without the steps before it.

    A lesson that no test walks to its end has nothing but these rows.
    """
    steps = lesson['steps']
    return not BUTTONS.search(steps[index]['target']) and not (
        walked and index in needs_the_walk(steps)
    )


def parts_of_steps(lessons, name, length):
    """The parts, from 1, in which a test walks a lesson some steps at a time."""
    steps = next(lesson['steps'] for lesson in lessons if lesson['id'] == name)
    return range(1, (len(steps) + length - 1) // length + 1)


def parts_of_a_long_walk(lessons, name):
    """The parts of ten steps of the tour or five of a lesson, whose cards settle more slowly."""
    return parts_of_steps(lessons, name, 10 if name == 'interface' else 5)


# The rows the app tests play one at a time. A check with an empty list has all its rows in the
# system tests.
APP_ROWS = json.loads(Path(__file__).with_name('short_walks.json').read_text(encoding='utf-8'))
# The parts in which a test goes back over two lessons, as the test cuts them.
WAYS_BACK = APP_ROWS['test_back_never_replays_an_already_satisfied_action']


def tour_walks(lessons):
    """Native row selectors for tour context, scrolling, and editing checks."""
    return (
        [
            f'every_tour_step_restores_context:{tour}-{part}'
            for tour in ('interface', 'tour-sidebar')
            for part in parts_of_steps(lessons, tour, 2)
        ]
        + [
            f'{function.removeprefix("test_")}:{tag}'
            for function in (
                'test_each_step_scrolls_only_to_the_nearest_visible_edge',
                'test_tour_context_survives_page_and_tab_changes',
            )
            for tag in APP_ROWS[function]
        ]
        + ['next_opens_the_steps_tabs_after_the_user_left_them:lesson-3.9']
        + ['a_settled_card_stands_still:lesson-3.2-32']
        + [
            f'next_keeps_a_text_edit_beside_a_main_view_step:{step}'
            for step in ('lesson-3.6-17', 'lesson-2.4-9')
        ]
        + [
            f'next_asks_before_it_leaves_a_text_edit:{answer}'
            for answer in APP_ROWS['test_next_asks_before_it_leaves_a_text_edit']
        ]
    )


# The seconds a row of the native navigation test gets; the named rows were measured to need more
# than 45 s, or nearly so, on a machine that does other work too.
TIME = {
    'timeout': 45,
    'limits': {
        'TutorialNavigation::test_' + row: 120
        for row in (
            'next_opens_the_steps_tabs_after_the_user_left_them:lesson-3.9',
            'a_settled_card_stands_still:lesson-3.2-32',
            # CI's shared machines stopped these at 45 s.
            'callout_is_one_opaque_curve_outline',
            'callout_vertical_margins_measure_visible_ink:dark',
            'callout_vertical_margins_measure_visible_ink:light',
            'field_pointer_aims_at_the_input_center:lesson-3.1-15',
            'lesson_starts_without_a_state_hint:lesson-2.1',
            'lesson_starts_without_a_state_hint:lesson-3.2',
            'navigation_chevron_ink_is_centred:callout',
            'navigation_chevron_ink_is_centred:status',
            'rightmost_strip_does_not_move_when_fit_status_appears',
            'invisible_target_has_an_explained_panel_fallback',
            *(f'back_never_replays_an_already_satisfied_action:{part}' for part in WAYS_BACK),
            *(f'tour_visits_every_workflow_page:part-{part}' for part in range(1, 5)),
            *(
                f'every_tour_step_restores_context:interface-{part}'
                for part in (9, *range(12, 20))
            ),
            *(
                f'every_tour_step_restores_context:tour-sidebar-{part}'
                for part in (4, 7, 8, 10, 11, 14)
            ),
        )
    }
    # A full geometry walk can already take 141 s to reach its last
    # observed field (retained lesson 3.2 replay). Its individual actions
    # keep the normal native readiness and response checks.
    | {
        'TutorialNavigation::test_all_lesson_pointers_keep_one_size_and_touch_the_target:'
        + lesson: 240
        for lesson in ('interface', 'lesson-2.1', 'lesson-3.2')
    }
    # These three complete tour walks took 109 to 126 s on the retained host.
    | {
        'TutorialNavigation::test_' + name: 240
        for name in (
            'disabled_tabs_have_exact_text_and_enabled_tabs_are_specific',
            'tour_groups_and_tabs_follow_live_layout_order',
            'tour_table_lifecycle_emits_no_qml_runtime_errors',
            'next_advances_after_each_stated_state:interface',
        )
    }
    # Follow the real modal and fit actions across both sidebar arrangements.
    | {'TutorialNavigation::test_pointer_directions_have_one_size_and_never_enter_the_target': 480}
    | {
        f'TutorialNavigation::test_named_parameter_rows_survive_view_changes:{lesson}-{mode}': 180
        for lesson in ('lesson-3.3', 'lesson-3.5')
        for mode in (
            'all-ascending',
            'all-descending',
            'filtered-ascending',
            'filtered-descending',
        )
    }
    # Measured at 170, 159 and 211 s: the way to their first step is long.
    | {
        'TutorialNavigation::test_back_never_replays_an_already_satisfied_action:' + part: 400
        for part in WAYS_BACK[-3:]
    },
}
