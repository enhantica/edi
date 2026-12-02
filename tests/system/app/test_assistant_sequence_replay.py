"""Replay captured sequence calls through the app and check the native report card."""

import os
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import CASES, FAMILIES
from tests.integration.app.assistant_sequence_replay import replay_turn
from tests.system.py.test_assistant_sequence_recordings import (
    PROVIDERS,
    compare,
    load_chatgpt_recording,
)

pytestmark = pytest.mark.skipif(
    os.name == 'nt', reason='The external offline peers use shell launchers'
)


def assert_displayed(table, rendered):
    expected = ' '.join(table.split())
    actual = ' '.join(' '.join(rendered).split())
    assert expected and expected in actual, (
        'The visible native fit card must show the engine report table verbatim'
    )


@pytest.fixture(scope='module')
def offline_fit_replays(tmp_path_factory):
    # Share each native replay between its structured result and visual card checks.
    # The peer only supplies a tool request and emits no fit numbers.
    source = CASES / 'pd-neut-cwl_lbco-hrpt/project'
    witness = tmp_path_factory.mktemp('offline-fit-reference') / 'engine'
    shutil.copytree(source, witness)
    scope = {'experiments': ['hrpt']}
    givens = {'subset': ['experiment.peak.broad_lorentz_x']}
    expected = edi.Project.load(witness).fit_sequence(scope=scope, givens=givens)
    assert expected['status'] == 'completed' and expected['parameters'], (
        'The controlled turn must correspond to an actual completed engine fit'
    )
    arguments = {'scope': scope, 'givens': givens}
    replays = {}
    with pytest.MonkeyPatch.context() as environment:
        for provider in PROVIDERS:
            path = tmp_path_factory.mktemp(f'offline-fit-{provider}')
            replays[provider] = replay_turn(path, environment, provider, source, arguments)
    table = expected.pop('table')
    return expected, table, replays


@pytest.mark.parametrize('provider', PROVIDERS)
def test_offline_fit_turn_reaches_each_real_adapter(offline_fit_replays, provider):
    expected, _, replays = offline_fit_replays
    report, _ = replays[provider]
    compare(expected, report)


@pytest.mark.parametrize('provider', PROVIDERS)
def test_offline_fit_card_displays_native_table(offline_fit_replays, provider):
    _, table, replays = offline_fit_replays
    _, rendered = replays[provider]
    assert_displayed(table, rendered)


@pytest.mark.parametrize('case', tuple(FAMILIES))
def test_chatgpt_capture_reaches_the_real_adapter_and_panel(tmp_path, monkeypatch, case):
    source = CASES / case / 'project'
    arguments, expected, table = load_chatgpt_recording(case)
    report, rendered = replay_turn(tmp_path, monkeypatch, 'chatgpt', source, arguments)
    compare(expected, report)
    assert_displayed(table, rendered)
