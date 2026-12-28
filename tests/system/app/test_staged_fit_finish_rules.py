"""Observe optional starts through visible stage actions."""

import pytest

from tests.fixtures.assistant_sequence.determined_terms import X, Y
from tests.fixtures.assistant_sequence.finish_rule_projects import (
    ASYMMETRY,
    MICROSTRAIN,
    finish_rule_project,
)
from tests.system.app.test_visible_staged_fit import (
    LOG,
    await_playback,
    native,
    settle,
    shown_fit,
    submit,
    watch_script,
)

CASES = {
    'optional-start': [X, Y, MICROSTRAIN],
    'optional-asymmetry': [ASYMMETRY],
}


def observe_finish_rule(folder, case):
    project = finish_rule_project(folder, case)
    with shown_fit(folder, project, CASES[case]) as actor:
        assert native.qml(actor, watch_script('starts', CASES[case])), (
            'Observe the native Fit button with its starting values'
        )
        submit(actor)
        settle(actor)
        await_playback(actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle')
        return native.qml(actor, LOG)


@pytest.fixture(scope='module')
def finish_rule_playbacks(tmp_path_factory):
    root = tmp_path_factory.mktemp('finish-rule-playbacks')
    playbacks = {}
    for case in CASES:
        try:
            playbacks[case] = observe_finish_rule(root / case, case)
        except AssertionError as error:
            playbacks[case] = error
    return playbacks


def finished_case(playbacks, case):
    observation = playbacks[case]
    if isinstance(observation, AssertionError):
        raise observation
    return observation


@pytest.mark.parametrize(
    ('case', 'direction'),
    [
        ('optional-start', X),
        ('optional-start', Y),
        ('optional-start', MICROSTRAIN),
        ('optional-asymmetry', ASYMMETRY),
    ],
    ids=['lorentz-x', 'lorentz-y', 'microstrain', 'extra-asymmetry'],
)
def test_optional_broadening_starts_at_the_value_of_the_project(
    finish_rule_playbacks, case, direction
):
    trace = finished_case(finish_rule_playbacks, case)
    start = trace['before']['values'].get(direction)
    # Everything ticked is fitted together first, from where the user left it.
    assert start is not None and start != 0, (
        f'The witness supplies a nonzero starting value before the assistant releases {direction}'
    )
    first = next((row for row in trace['clicks'] if direction in row['free']), None)
    assert first and first['visible'] and first['pointer'], (
        f'The optional broadening direction {direction} must reach a real first Fit click'
    )
    assert first is trace['clicks'][0], f'The first Fit click already releases {direction}'
    assert first['values'][direction] == start, (
        f'The first visible release of {direction} starts at the value the project has'
    )
