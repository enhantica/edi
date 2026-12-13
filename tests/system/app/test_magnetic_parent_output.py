"""Check the real Structure fields for a magnetic file's parent and wave."""

import pytest

from tests.integration.app.native_actor import streamed_actor

__all__ = ['streamed_actor']

NATIVE_FILE = 'tst_magnetic_parent_output.qml'
QML = 'MagneticParentOutput'
PARENTS = ('numeric-p1', 'named-immm')
PROPAGATION = (
    'bns-only',
    'operators-only',
    'identity-explicit',
    'identity-shorthand',
    'identity-arithmetic',
    'transformed',
    'reversing',
    'written',
)
NATIVE_SELECTORS = {
    **{
        f'test_propagation_empty_state[{case}]': f'{QML}::test_propagation_empty_state:{case}'
        for case in PROPAGATION
    },
    **{f'test_resolved_parent[{case}]': f'{QML}::test_resolved_parent:{case}' for case in PARENTS},
}


@pytest.mark.parametrize('case', PROPAGATION)
def test_propagation_empty_state(streamed_actor, case):
    streamed_actor.run(NATIVE_SELECTORS[f'test_propagation_empty_state[{case}]'])


@pytest.mark.parametrize('case', PARENTS)
def test_resolved_parent(streamed_actor, case):
    streamed_actor.run(NATIVE_SELECTORS[f'test_resolved_parent[{case}]'])
