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

# The captured first trial is the scale only for the two single-crystal projects.
# The SEPD and BEER trials use a TOF offset and the CW powder trials use a 2θ offset.
FIRST_STAGE_TERMS = {
    'pd-neut-cwl_lbco-hrpt': {'scale', 'cell', '2θ offset'},
    'pd-neut-tof_ferrite-austenite-beer_joint': {'scale', 'tof offset'},
    'pd-neut-tof_si-sepd': {'scale', 'cell', 'tof offset'},
    'pd-neut-xray-cwl_pbso4-d1a-lab': {'scale', 'cell', '2θ offset'},
    'pd-xray-cwl_pbso4-lab': {'scale', 'cell', '2θ offset'},
    'sc-neut-cwl_pr2nio4-5c2': {'scale'},
    'sc-neut-tof_taurine-senju': {'scale'},
}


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
    compare(expected, observed)


@pytest.mark.parametrize('case', tuple(FAMILIES))
def test_chatgpt_capture_displays_native_table(case, native_capture_replays):
    _, observed, rendered = native_capture_replays[case]
    stages = assert_displayed(observed, rendered)
    assert stages and set(stages[0][1]) == FIRST_STAGE_TERMS[case], (
        f'The first stage must name the directions actually freed for {case}'
    )
