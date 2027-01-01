"""One real Analysis project shared by its field predecessor and pointer assertions."""

import pytest

from tests.system.py.test_tutorial_navigation import (
    ALL_CASES,
    actor_for_cases,
    analysis_field_case,
    check_pointer_row,
)

pytestmark = pytest.mark.live_examples(
    'The lessons are walked on the example files they are written for.'
)
CASES = [case for case in ALL_CASES if analysis_field_case(case, 'lesson-6.4')]


@pytest.fixture(scope='module')
def navigation_actor(request, tmp_path_factory):
    yield from actor_for_cases(request, tmp_path_factory, CASES)


@pytest.mark.parametrize('case', CASES)
def test_written_tutorial_navigation(case, navigation_actor):
    check_pointer_row(case, navigation_actor.run('TutorialNavigation::test_' + case))
