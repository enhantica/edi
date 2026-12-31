"""The recipe observer's own controls run at the declared nightly system cadence."""

import pytest

from tests.system.py.test_tutorial_recipe_preservation import observe_states


@pytest.fixture(scope='module')
def states(tmp_path_factory):
    return observe_states(tmp_path_factory)


def test_recipe_observer_has_a_real_positive_control(states):
    assert states['native_runs']['controls']['returncode'] == 0, (
        'Every independent native clock, fit grammar, menu and model control completes normally'
    )
    assert 'controls' not in states['transport_errors'], (
        'Native model-control JSON remains strict rather than replacing malformed data'
    )
    assert states['data_menu_controls'] == [{'closed': 0, 'opened': 1, 'closed_after': 0}], (
        'The From file observer sees the genuine original menu before measured data exists'
    )
    assert states['clock_controls'] == [{'delta': 156, 'monotonic': True}], (
        'Native boundary observations require the independently exercised '
        'monotonic animation clock'
    )
    assert states['menu_controls'] == [{'closed': 0, 'opened': 1, 'closed_after': 0}], (
        'The original-menu observer must pass its genuine closed/opened/Escape control '
        'before its native state observations are qualified'
    )
    found = [row for row in states['records'] if row['id'] == 'observer-control']
    assert len(found) == 1, (
        'The boundary observer reaches an independently authored real app model'
    )
    assert found[0]['values']['lbco.cell.length_a'] == pytest.approx(3.89), (
        'The passive observer reads the independent onboarding structure cell, without changing it'
    )
    assert found[0]['experiments'], (
        'The passive observer reads the actual experiment text and settings'
    )
