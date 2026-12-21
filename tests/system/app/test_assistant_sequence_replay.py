"""Replay captured sequence calls through the app and check the native report card."""

import os
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import CASES
from tests.integration.app.assistant_sequence_replay import replay_turn
from tests.integration.app.fit_report_view import assert_report_tables, report_link
from tests.system.py.test_assistant_sequence_recordings import (
    PROVIDERS,
    compare,
)

pytestmark = pytest.mark.skipif(
    os.name == 'nt', reason='The external offline peers use shell launchers'
)


def assert_displayed(report, rendered):
    stages = assert_report_tables(rendered, report)
    assert report_link(rendered), 'The native fit card must end with a link to the Report page'
    return stages


@pytest.fixture(scope='module')
def offline_fit_replays(tmp_path_factory):
    # Share each native replay between its structured result and visual card checks.
    # The peer only supplies a tool request and emits no fit numbers.
    source = CASES / 'pd-neut-cwl_lbco-hrpt/project'
    witness = tmp_path_factory.mktemp('offline-fit-reference') / 'engine'
    shutil.copytree(source, witness)
    scope = {'experiments': ['hrpt']}
    givens = {'subset': ['experiment.instrument_profile.broad_lorentz_x']}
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
    expected.pop('table')
    return expected, replays


@pytest.mark.parametrize('provider', PROVIDERS)
def test_offline_fit_turn_reaches_each_real_adapter(offline_fit_replays, provider):
    expected, replays = offline_fit_replays
    report, _ = replays[provider]
    compare(expected, report)


@pytest.mark.parametrize('provider', PROVIDERS)
def test_offline_fit_card_displays_native_table(offline_fit_replays, provider):
    expected, replays = offline_fit_replays
    _, rendered = replays[provider]
    stages = assert_displayed(expected, rendered)
    assert stages and all(
        len(terms) == 1 and 'lorentz' in terms[0] and terms[0].endswith(' x')
        for _, terms in stages
    ), 'The Lorentz-X-only replay must name that width in every fitted stage'
