"""Replay the captured ChatGPT exchanges through the real desktop assistant."""

import os

import pytest

from tests.fixtures.assistant_sequence.oracles import CASES, FAMILIES
from tests.integration.app.assistant_sequence_replay import replay_turn
from tests.system.app.test_assistant_sequence_replay import assert_displayed
from tests.system.py.test_assistant_sequence_recordings import compare, load_chatgpt_recording

pytestmark = pytest.mark.skipif(os.name == 'nt', reason='The offline peers use shell launchers')


@pytest.fixture(scope='module')
def native_capture_replays(tmp_path_factory):
    results = {}
    with pytest.MonkeyPatch.context() as environment:
        for case in FAMILIES:
            capture, arguments, table = load_chatgpt_recording(case)
            path = tmp_path_factory.mktemp(case)
            report, rendered = replay_turn(
                path, environment, 'chatgpt', CASES / case / 'project', arguments, capture=capture
            )
            results[case] = capture['report'], table, report, rendered
    return results


@pytest.mark.parametrize('case', tuple(FAMILIES))
def test_chatgpt_capture_reaches_the_real_adapter(case, native_capture_replays):
    expected, _, observed, _ = native_capture_replays[case]
    compare(expected, observed)


@pytest.mark.parametrize('case', tuple(FAMILIES))
def test_chatgpt_capture_displays_native_table(case, native_capture_replays):
    _, table, _, rendered = native_capture_replays[case]
    assert_displayed(table, rendered)
