"""Exercise the actual magnetic launchers and mode controls in a focused Qt window."""

import pytest

from tests.integration.app.native_actor import streamed_actor

__all__ = ['streamed_actor']

NATIVE_FILE = 'tst_magnetic_mode_support.qml'
ROUTES = ('tools', 'structure_kind')
HANDOFF = 'MagneticModeSupport::test_recordless_parent_handoff'
NATIVE_SELECTORS = {
    'test_coupled_add': 'MagneticModeSupport::test_coupled_add',
    'test_coupled_support': 'MagneticModeSupport::test_coupled_support',
    **{
        f'test_recordless_parent_handoff[{parent}-{route}]': f'{HANDOFF}:{parent}-{route}'
        for parent in ('named', 'numeric')
        for route in ROUTES
    },
    **{
        f'test_magnetic_mode_round_trip[{route}]': f'MagneticModeSupport::test_round_trip:{route}'
        for route in ROUTES
    },
}


def test_coupled_add(streamed_actor):
    streamed_actor.run(NATIVE_SELECTORS['test_coupled_add'])


def test_coupled_support(streamed_actor):
    streamed_actor.run(NATIVE_SELECTORS['test_coupled_support'])


@pytest.mark.parametrize('route', ROUTES)
@pytest.mark.parametrize('parent', ['named', 'numeric'])
def test_recordless_parent_handoff(streamed_actor, parent, route):
    streamed_actor.run(NATIVE_SELECTORS[f'test_recordless_parent_handoff[{parent}-{route}]'])


@pytest.mark.parametrize('route', ROUTES)
def test_magnetic_mode_round_trip(streamed_actor, route):
    streamed_actor.run(NATIVE_SELECTORS[f'test_magnetic_mode_round_trip[{route}]'])
