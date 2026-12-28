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
def offline_fit_reference(tmp_path_factory):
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
    expected.pop('table')
    return expected, source, {'scope': scope, 'givens': givens}


@pytest.fixture(scope='module', params=PROVIDERS)
def offline_fit_replay(tmp_path_factory, request, offline_fit_reference):
    # Share one native replay between that provider's structured and visual checks.
    expected, source, arguments = offline_fit_reference
    provider = request.param
    with pytest.MonkeyPatch.context() as environment:
        path = tmp_path_factory.mktemp(f'offline-fit-{provider}')
        return expected, replay_turn(path, environment, provider, source, arguments)


def test_offline_fit_turn_reaches_each_real_adapter(offline_fit_replay):
    expected, (report, _) = offline_fit_replay
    compare(expected, report)
    assert {field: report[field] for field in ('fitting_mode', 'notes', 'steps')} == {
        field: expected[field] for field in ('fitting_mode', 'notes', 'steps')
    }, 'The provider gets the same mode, note rows and step rows as Python'


def test_offline_fit_card_displays_native_table(offline_fit_replay):
    expected, (_, rendered) = offline_fit_replay
    stages = assert_displayed(expected, rendered)
    # What is ticked is fitted at once. Without a ticked scale no second try follows (ADR-0171).
    assert [terms for _, terms in stages] == [('all selected parameters at once',)], (
        'The Lorentz-X replay must show its one step and name what that step fits'
    )
