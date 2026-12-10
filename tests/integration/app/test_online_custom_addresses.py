"""Replay HTTP responses through the existing From web surfaces."""

import json

import pytest

from tests.integration.app.online_load_host import ROOT, run_online_host
from tests.system.py import test_online_link_delivery

loopback_host = test_online_link_delivery.host
GITHUB_PAYLOAD = '/o/r/7e21c52fdc7c25f68247244351f775b980ea35ba/d/lbco.cif'


@pytest.fixture(scope='module')
def address_host(tmp_path_factory):
    with pytest.MonkeyPatch.context() as environment:
        environment.setenv('NO_PROXY', '127.0.0.1')
        environment.setenv('no_proxy', '127.0.0.1')
        with run_online_host(
            tmp_path_factory.mktemp('online-address'),
            load_groups_only=True,
            session_type='OnlineLinkAddressSession',
            failure_entries=False,
            offline_http=True,
        ) as host:
            yield host


@pytest.mark.parametrize(
    ('kind', 'request_path'),
    [
        pytest.param('direct-structure', '/d/lbco.cif', id='direct-structure'),
        pytest.param('direct-experiment', '/d/lbco_hrpt.edi', id='direct-experiment'),
        pytest.param('direct-folder', '/d/structures/lbco.cif', id='direct-folder'),
        pytest.param('github-file', GITHUB_PAYLOAD, id='github-file'),
        pytest.param('github-folder', GITHUB_PAYLOAD, id='github-folder'),
    ],
)
def test_custom_web_location_uses_existing_loader(address_host, loopback_host, kind, request_path):
    base, payloads, requests, _, _ = loopback_host
    collection = ROOT / 'tests/fixtures/online_sources/easydiffraction'
    relative = (
        'experiments/lbco_hrpt.edi' if kind == 'direct-experiment' else 'structures/lbco.cif'
    )
    payloads[request_path] = (collection / relative).read_bytes()
    (address_host.mailbox / 'custom-address.json').write_text(json.dumps({'base': base}))
    address_host.check('address', kind)
    assert [path for path, _ in requests] == [request_path], (
        'The worker must request exactly the selected payload, including any pinned GitHub commit'
    )


@pytest.fixture
def measured_address_host(tmp_path, monkeypatch, loopback_host):
    base, payloads, requests, _, _ = loopback_host
    monkeypatch.setenv('NO_PROXY', '127.0.0.1')
    monkeypatch.setenv('no_proxy', '127.0.0.1')
    data = ROOT / 'tests/fixtures/online_links'
    archive = (data / 'public_replay.h5').read_bytes()
    for extension in ('h5', 'nxs'):
        payloads[f'/measured.{extension}'] = archive
    reference = json.loads((data / 'public_nexus.json').read_text())
    mailbox = tmp_path / 'online-measured'
    mailbox.mkdir()
    (mailbox / 'measured-address.json').write_text(json.dumps({'base': base, **reference}))
    with run_online_host(
        mailbox,
        load_groups_only=True,
        session_type='OnlineLinkAddressSession',
        failure_entries=False,
    ) as online:
        yield online, requests


@pytest.mark.parametrize('extension', ['nxs', 'h5'])
def test_nexus_and_hdf5_web_addresses_reach_measured_data_loader(measured_address_host, extension):
    online, requests = measured_address_host
    online.check('measured_address', extension)
    assert any(path == f'/measured.{extension}' for path, _ in requests), (
        'The app must read the measured source from the loopback HTTP server'
    )


def test_from_web_source_selector_displays_web_address(address_host):
    address_host.check('address_source_caption')
