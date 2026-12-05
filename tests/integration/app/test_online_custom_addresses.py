"""Replay HTTP responses through the existing From web surfaces."""

import pytest

from tests.integration.app.online_load_host import run_online_host


@pytest.fixture(scope='module')
def address_host(tmp_path_factory):
    with run_online_host(
        tmp_path_factory.mktemp('online-address'),
        load_groups_only=True,
        session_type='OnlineLinkAddressSession',
        failure_entries=False,
        offline_http=True,
    ) as host:
        yield host


@pytest.mark.parametrize(
    'kind',
    ['direct-structure', 'direct-experiment', 'direct-folder', 'github-file', 'github-folder'],
)
def test_custom_web_location_uses_existing_loader(address_host, kind):
    address_host.check('address', kind)
