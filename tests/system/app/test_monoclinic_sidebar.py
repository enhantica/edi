"""Use one real magnetic Add to observe the new structure in each sidebar pane."""

import json

import pytest

from tests.integration.app.native_actor import NativeActor


@pytest.fixture(scope='module')
def candidate_sidebar(tmp_path_factory):
    selector = 'MagneticOperatorWorkflow::test_monoclinic_candidate_sidebar'
    actor = NativeActor(
        tmp_path_factory.mktemp('monoclinic-sidebar'),
        'tst_magnetic_operator_workflow.qml',
        [selector],
        timeout=30,
    )
    try:
        output = actor.run(selector)
    finally:
        actor.close()
    marker = 'MONOCLINIC_SIDEBAR '
    receipts = [line.split(marker, 1)[1] for line in output.splitlines() if marker in line]
    assert len(receipts) == 1, 'Adding the BNS 14.82 candidate produces one sidebar observation'
    return json.loads(receipts[0])


def test_candidate_settings_are_right_handed_and_monoclinic(candidate_sidebar):
    assert candidate_sidebar['settings'] == [], (
        'BNS 14.82 offers right-handed settings of its own family without a suffix: '
        + repr(candidate_sidebar['settings'])
    )


def test_candidate_groups_follow_the_info_and_extra_order(candidate_sidebar):
    assert candidate_sidebar['placement'] == [], (
        'The added candidate places crystal and magnetic input and output groups in order: '
        + repr(candidate_sidebar['placement'])
    )


def test_candidate_has_the_tabulated_and_operator_derived_symbols(candidate_sidebar):
    assert candidate_sidebar['symbols'] == [], (
        'The added candidate shows the independently tabulated and operator-derived symbols: '
        + repr(candidate_sidebar['symbols'])
    )
