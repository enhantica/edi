"""Exercise the two magnetic toolbar rows through native pointer input."""

import pytest

from tests.integration.app.native_actor import NativeActor

CASES = [
    'all_l_arms_are_four_distinct_chips',
    'chosen_order_uses_the_existing_start_selector',
    'cubic_order_choices:same_star',
    'cubic_order_choices:different_stars',
    'gamma_can_add_a_member_from_another_star',
    'input_and_view_are_two_rendered_rows',
    'two_arms_make_two_chips_and_issue_a_request',
    'view_filter_keeps_the_request',
]
NATIVE_FILE = 'tst_magnetic_k_set.qml'
NATIVE_SELECTORS = {
    f'test_magnetic_k_selection[{case}]': 'MagneticKSet::test_' + case for case in CASES
}


@pytest.fixture(scope='module')
def actor(request, tmp_path_factory):
    selected = [
        item.name
        for item in request.session.items
        if getattr(item, 'module', None) is request.module
    ]
    assert selected == [name for name in NATIVE_SELECTORS if name in selected], (
        'Magnetic toolbar actors retain Qt function order in the shared native host'
    )
    native = NativeActor(
        tmp_path_factory.mktemp('magnetic-k-owner'),
        NATIVE_FILE,
        [NATIVE_SELECTORS[name] for name in selected],
        timeout=75 if any('cubic_order_choices' in name for name in selected) else 20,
    )
    try:
        yield native
    finally:
        native.close()


@pytest.mark.parametrize('case', CASES)
def test_magnetic_k_selection(case, actor):
    actor.run('MagneticKSet::test_' + case)
