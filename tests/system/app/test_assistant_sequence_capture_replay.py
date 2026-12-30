"""Replay the captured ChatGPT exchanges through the real desktop assistant."""

import os

import pytest

from tests.fixtures.assistant_sequence.oracles import FAMILIES
from tests.integration.app.assistant_sequence_replay import replay_fit_reply
from tests.system.app.test_assistant_sequence_replay import assert_displayed
from tests.system.py.test_assistant_sequence_recordings import (
    compare,
    fit_capture_directly,
    load_chatgpt_recording,
    prepare_chatgpt_project,
)

pytestmark = pytest.mark.skipif(os.name == 'nt', reason='The offline peers use shell launchers')


@pytest.fixture(scope='module', params=tuple(FAMILIES))
def native_capture_replays(request, tmp_path_factory):
    case = request.param
    path = tmp_path_factory.mktemp(case)
    source = prepare_chatgpt_project(case, path / case)
    capture, arguments, _ = load_chatgpt_recording(case, source)
    with pytest.MonkeyPatch.context() as environment:
        reply, rendered = replay_fit_reply(
            path, environment, 'chatgpt', source, arguments, capture=capture
        )
    return case, reply, rendered, source, arguments


def test_chatgpt_capture_reaches_the_real_adapter(native_capture_replays):
    case, reply, _, source, arguments = native_capture_replays
    expected, _ = fit_capture_directly(source, arguments)
    observed = reply['report']
    assert isinstance(observed, dict), f'{case}: the current adapter supplies a JSON report object'
    assert expected.keys() == observed.keys(), (
        f'{case}: report schema differs from the direct current engine. '
        f'Direct engine only: {sorted(expected.keys() - observed.keys())}. '
        f'Adapter only: {sorted(observed.keys() - expected.keys())}.'
    )
    compare(expected, observed)


def test_chatgpt_capture_displays_native_table(native_capture_replays):
    case, reply, rendered, _, _ = native_capture_replays
    titles = assert_displayed(reply['report'], rendered)
    # Each archived project has a ticked scale. ADR-0171 rule 2 tries the ticked set together,
    # then retries from the start with scales alone before bringing back the ticked set.
    assert list(dict.fromkeys(titles))[:3] == [
        'Step 1: All selected parameters at once',
        'Step 2: Scale',
        'Step 3: All selected parameters at once, second attempt',
    ], f'The native card must distinguish the two attempts and their scale-first step for {case}'
