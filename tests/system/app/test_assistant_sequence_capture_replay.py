"""Replay the captured ChatGPT exchanges through the real desktop assistant."""

import os

import pytest

from tests.fixtures.assistant_sequence.oracles import FAMILIES
from tests.integration.app.assistant_sequence_replay import replay_turn
from tests.system.app.test_assistant_sequence_replay import assert_displayed
from tests.system.py.test_assistant_sequence_recordings import (
    compare,
    load_chatgpt_recording,
    prepare_chatgpt_project,
)

pytestmark = pytest.mark.skipif(os.name == 'nt', reason='The offline peers use shell launchers')


@pytest.fixture(scope='module')
def native_capture_replays(tmp_path_factory):
    results = {}
    with pytest.MonkeyPatch.context() as environment:
        for case in FAMILIES:
            path = tmp_path_factory.mktemp(case)
            source = prepare_chatgpt_project(case, path / 'capture-input')
            capture, arguments, _ = load_chatgpt_recording(case, source)
            report, rendered = replay_turn(
                path, environment, 'chatgpt', source, arguments, capture=capture
            )
            results[case] = capture['report'], report, rendered
    return results


@pytest.mark.parametrize('case', tuple(FAMILIES))
def test_chatgpt_capture_reaches_the_real_adapter(case, native_capture_replays):
    expected, observed, _ = native_capture_replays[case]
    assert isinstance(observed, dict), f'{case}: the current adapter supplies a JSON report object'
    assert expected.keys() == observed.keys(), (
        f'{case}: report schema differs from the verified recording. '
        f'Archived only: {sorted(expected.keys() - observed.keys())}. '
        f'Current only: {sorted(observed.keys() - expected.keys())}.'
    )
    compare(expected, observed)


@pytest.mark.parametrize('case', tuple(FAMILIES))
def test_chatgpt_capture_displays_native_table(case, native_capture_replays):
    _, observed, rendered = native_capture_replays[case]
    stages = assert_displayed(observed, rendered)
    # Each archived project has a ticked scale. ADR-0171 rule 2 tries the ticked set together,
    # then retries from the start with scales alone before bringing back the ticked set.
    first_steps = dict(stages)
    assert [first_steps.get(step) for step in (1, 2, 3)] == [
        ('all selected parameters at once',),
        ('scale',),
        ('all selected parameters at once',),
    ], f'The native card must name the initial fit and scale-first retry in order for {case}'
