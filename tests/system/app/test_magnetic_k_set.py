"""Exercise the two magnetic toolbar rows through native pointer input."""

import pytest

from tests.integration.app.native_actor import NativeActor

CASES = [
    'all_l_arms_are_four_distinct_chips',
    'input_and_view_are_two_rendered_rows',
    'two_arms_make_two_chips_and_issue_a_request',
    'view_filter_keeps_the_request',
]
NATIVE_FILE = 'tst_magnetic_k_set.qml'
NATIVE_SELECTORS = {
    f'test_magnetic_k_selection[{case}]': 'MagneticKSet::test_' + case for case in CASES
}


@pytest.mark.parametrize('case', CASES)
def test_magnetic_k_selection(case, tmp_path):
    selector = 'MagneticKSet::test_' + case
    actor = NativeActor(tmp_path, NATIVE_FILE, [selector])
    try:
        actor.run(selector)
    finally:
        actor.close()
