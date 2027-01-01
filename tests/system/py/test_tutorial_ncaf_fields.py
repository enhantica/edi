"""One real Analysis project shared by its field predecessor and pointer assertions."""

import pytest

from tests.system.py.test_tutorial_navigation import (
    ALL_CASES,
    analysis_field_case,
    authored_view_receipts,  # noqa: F401 - shared real tutorial replay fixture
    check_replayed_view,
    navigation_actor,  # noqa: F401 - shared native tutorial fixture
    replay_host,  # noqa: F401 - fixture used by authored_view_receipts
    replayed_view_case,
)

pytestmark = pytest.mark.live_examples(
    'The lessons are walked on the example files they are written for.'
)
CASES = [case for case in ALL_CASES if analysis_field_case(case, 'lesson-6.3')]


@pytest.mark.parametrize('case', CASES)
def test_written_tutorial_navigation(case, request):
    path = replayed_view_case(case)
    if path:
        check_replayed_view(request.getfixturevalue('authored_view_receipts'), path)
    else:
        request.getfixturevalue('navigation_actor')(case)
