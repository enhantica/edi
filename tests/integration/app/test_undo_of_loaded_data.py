"""Undo and Redo of measured data loaded into a created experiment, before and after a save."""

import pytest

from tests.integration.app.online_load_host import run_online_host
from tests.integration.app.test_create_every_experiment_type import KINDS, type_inputs


@pytest.fixture(scope='module')
def loaded_data_host(tmp_path_factory):
    mailbox = tmp_path_factory.mktemp('undo-loaded-data')
    type_inputs(mailbox)
    with run_online_host(
        mailbox,
        session_type='CreateEveryTypeSession',
        failure_entries=False,
        request_timeout=90,
        hover_enabled=True,
        load_groups_only=True,
    ) as host:
        host.check('ground')
        yield host


@pytest.mark.parametrize('state', ['loaded', 'saved', 'opened'])
@pytest.mark.parametrize('kind', KINDS)
def test_loading_data_can_be_undone_and_redone(loaded_data_host, kind, state):
    loaded_data_host.check('undo_load', f'{kind}-{state}')
