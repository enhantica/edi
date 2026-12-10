"""Replay HTTP responses through the production web address window."""

import json

import pytest

from tests.fixtures.online_links.http import github_loopback_tls, serve_online_files
from tests.integration.app.online_load_host import ROOT, run_online_host

KINDS = ('direct-structure', 'direct-experiment', 'direct-folder', 'github-file', 'github-folder')
COMMIT = '7e21c52fdc7c25f68247244351f775b980ea35ba'
GITHUB_PAYLOAD = f'/o/r/{COMMIT}/d/lbco.cif'


@pytest.fixture
def address_host(tmp_path):
    github_tls, certificate = github_loopback_tls(tmp_path)
    with (
        serve_online_files(github_tls=github_tls) as (base, payloads, requests, _, _),
        pytest.MonkeyPatch.context() as environment,
    ):
        environment.setenv('NO_PROXY', '127.0.0.1')
        environment.setenv('no_proxy', '127.0.0.1')
        # The scripted Qt manager resolves the address. The download worker uses its own manager.
        for key in ('http_proxy', 'https_proxy', 'HTTP_PROXY', 'HTTPS_PROXY'):
            environment.setenv(key, base)
        sample = ROOT / 'tests/fixtures/online_sources/easydiffraction'
        for url, path in {
            '/d/index.json': 'index.json',
            '/d/lbco.cif': 'structures/lbco.cif',
            '/d/structures/lbco.cif': 'structures/lbco.cif',
            '/d/lbco_hrpt.edi': 'experiments/lbco_hrpt.edi',
            GITHUB_PAYLOAD: 'structures/lbco.cif',
        }.items():
            payloads[url] = (sample / path).read_bytes()
        mailbox = tmp_path / 'online-address'
        mailbox.mkdir()
        (mailbox / 'web-address-origin').write_text(base, encoding='utf-8')
        (mailbox / 'github-loopback-certificate').write_text(
            certificate.as_uri(), encoding='utf-8'
        )
        with run_online_host(
            mailbox,
            load_groups_only=True,
            session_type='OnlineLinkAddressSession',
            failure_entries=False,
            offline_http=True,
        ) as qt:
            yield qt, requests


@pytest.mark.parametrize('kind', KINDS)
def test_custom_web_location_uses_existing_loader(address_host, kind):
    qt, requests = address_host
    before = len(requests)
    qt.check('address', kind)
    expected = {
        'direct-structure': {'/d/lbco.cif'},
        'direct-experiment': {'/d/lbco_hrpt.edi'},
        'direct-folder': {'/d/index.json', '/d/structures/lbco.cif'},
        'github-file': {GITHUB_PAYLOAD},
        'github-folder': {GITHUB_PAYLOAD},
    }[kind]
    paths = {path for path, _ in requests[before:]}
    assert expected <= paths, 'The address window delivers the original payload from loopback'
    if kind == 'github-folder':
        assert paths == expected, 'The native download fetches the pinned direct member only'


@pytest.fixture
def measured_address_host(tmp_path, monkeypatch):
    with serve_online_files() as (base, payloads, requests, _, _):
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
    qt, _ = address_host
    qt.check('address_source_caption')
