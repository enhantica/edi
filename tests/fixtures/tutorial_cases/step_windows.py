"""Which steps of a lesson a test can open alone, read from the lesson's own record."""

import re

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
# Buttons, which have no input field to point at.
BUTTONS = re.compile(r'\.(create|append|estimate|clearFilters|apply)$')


def needs_the_walk(steps):
    """The steps only the walk of the whole lesson can measure: earlier steps open their window."""
    return {
        index
        for index in behind_an_opened_window(steps)
        if not OPENED_ALONE.search(steps[index]['target'])
    }


def field_measured_alone(lesson, index):
    """Whether the step's field is measured without the steps before it."""
    steps = lesson['steps']
    return not BUTTONS.search(steps[index]['target']) and index not in needs_the_walk(steps)


def parts_of_steps(lessons, name, length):
    """The parts, from 1, in which a test walks a lesson some steps at a time."""
    steps = next(lesson['steps'] for lesson in lessons if lesson['id'] == name)
    return range(1, (len(steps) + length - 1) // length + 1)


def tens_of_steps(lessons, name):
    """The parts of ten steps of a lesson."""
    return parts_of_steps(lessons, name, 10)


# The parts in which a test goes back over two lessons, as the test cuts them.
WAYS_BACK = [
    f'{lesson}-{part}'
    for lesson, last in (('lesson-2.1', 6), ('lesson-3.2', 9))
    for part in range(1, last + 1)
]


def tour_walks(lessons):
    """The rows that walk the two tours of the workflow pages two steps at a time."""
    return (
        [
            f'every_tour_step_restores_context:{tour}-{part}'
            for tour in ('interface', 'tour-sidebar')
            for part in parts_of_steps(lessons, tour, 2)
        ]
        + [
            f'each_step_scrolls_only_to_the_nearest_visible_edge:{page}'
            for page in ('project', 'structure', 'experiment', 'analysis')
        ]
        + [
            f'tour_context_survives_page_and_tab_changes:{tour}-{way}'
            for tour in ('interface', 'tour-sidebar')
            for way in ('jump', 'back')
        ]
        + ['next_opens_the_steps_tabs_after_the_user_left_them:lesson-2.3-10']
        + ['a_settled_card_stands_still:lesson-3.2-32']
        + [
            f'next_keeps_a_text_edit_beside_a_main_view_step:{step}'
            for step in ('lesson-3.6-17', 'lesson-2.4-9')
        ]
        + [
            f'next_asks_before_it_leaves_a_text_edit:{answer}'
            for answer in (
                'cancel',
                'apply-mouse',
                'apply-keyboard',
                'discard-mouse',
                'discard-keyboard',
            )
        ]
    )


# The seconds a row of the native navigation test gets; the named rows were measured to need more
# than 45 s, or nearly so, on a machine that does other work too.
TIME = {
    'timeout': 45,
    'limits': {
        'TutorialNavigation::test_' + row: 120
        for row in (
            'each_step_scrolls_only_to_the_nearest_visible_edge:analysis',
            'next_opens_the_steps_tabs_after_the_user_left_them:lesson-2.3-10',
            *(
                f'next_asks_before_it_leaves_a_text_edit:{answer}-{by}'
                for answer in ('apply', 'discard')
                for by in ('mouse', 'keyboard')
            ),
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
    | {
        f'TutorialNavigation::test_tour_context_survives_page_and_tab_changes:{tour}-{way}': 400
        for tour in ('interface', 'tour-sidebar')
        for way in ('jump', 'back')
    }
    # Measured at 170, 159 and 211 s: the way to their first step is long.
    | {
        f'TutorialNavigation::test_back_never_replays_an_already_satisfied_action:lesson-3.2-{part}': 400
        for part in (7, 8, 9)
    },
}
