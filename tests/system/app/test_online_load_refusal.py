"""Exercise all-or-nothing web loads and partial recovery of saved links on loopback."""

import json

import pytest

from tests.fixtures.joint_series import cases
from tests.fixtures.online_links.http import serve_online_files
from tests.fixtures.online_links.project import FIXTURE, digest
from tests.integration.app.online_load_host import run_online_host
from tests.system.app.test_gsas_measured_refusal import bank_file


@pytest.fixture
def online_project(tmp_path, monkeypatch):
    with serve_online_files() as (origin, payloads, requests, _, _):
        monkeypatch.setenv('NO_PROXY', '127.0.0.1')
        monkeypatch.setenv('no_proxy', '127.0.0.1')
        monkeypatch.setenv('EDI_CACHE_DIR', str(tmp_path / 'cache'))
        # A plain index-free directory lists one valid pattern before its GSAS member.
        payloads['/folder/'] = (
            b'<a href="01-good.dat">01-good.dat</a><a href="02-gsas.dat">02-gsas.dat</a>'
        )
        payloads['/folder/01-good.dat'] = b'20 25 5\n35 36 6\n50 49 7\n'
        payloads['/folder/02-gsas.dat'] = bank_file(2).encode()
        payloads['/nexus-folder/'] = (
            b'<a href="01-good.nxs">01-good.nxs</a><a href="02-good.h5">02-good.h5</a>'
        )
        for name in ('01-good.nxs', '02-good.h5'):
            payloads[f'/nexus-folder/{name}'] = (FIXTURE / 'centres.h5').read_bytes()
        # The same authored plain pattern is supported even when an earlier link is refused.
        payloads['/01-q.h5'] = (FIXTURE / 'q_without_wavelength.h5').read_bytes()
        payloads['/02-good.dat'] = payloads['/folder/01-good.dat']
        legacy = cases.base_project(tmp_path / 'legacy')
        for name, leaf in zip(cases.BANKS, ('01-q.h5', '02-good.dat'), strict=True):
            experiment = next((legacy / 'experiments').glob(f'*_{name}.edi'))
            source = experiment.read_text().split('\nloop_\n_data.two_theta\n', 1)[0]
            contents = payloads['/' + leaf]
            experiment.write_text(
                source
                + f'\n_data_source.url {origin}/{leaf}\n'
                + f'_data_source.digest {digest(contents)}\n'
                + f'_data_source.bytes {len(contents)}\n'
            )
        mailbox = tmp_path / 'online-refusal'
        mailbox.mkdir()
        (mailbox / 'web-address-origin').write_text(origin, encoding='utf-8')
        (mailbox / 'legacy-links.json').write_text(
            json.dumps({
                'project': legacy.as_uri(),
                'refused': cases.BANKS[0],
                'usable': cases.BANKS[1],
            }),
            encoding='utf-8',
        )
        with run_online_host(
            mailbox,
            load_groups_only=True,
            session_type='OnlineLoadRefusalSession',
            failure_entries=False,
        ) as qt:
            yield qt, requests


@pytest.mark.parametrize('storage', ['linked', 'copied'])
def test_downloaded_folder_refuses_the_later_gsas_member(online_project, storage):
    qt, requests = online_project
    qt.check('folder_refusal', storage)
    paths = [path for path, _ in requests]
    assert {'/folder/01-good.dat', '/folder/02-gsas.dat'} <= set(paths), (
        'The request reaches both the valid and GSAS files in the actual downloaded folder'
    )
    assert paths.index('/folder/01-good.dat') < paths.index('/folder/02-gsas.dat'), (
        'The valid member is received before the GSAS member that refuses the load'
    )


@pytest.mark.parametrize('storage', ['nexus-linked', 'nexus-copied'])
def test_downloaded_folder_refuses_a_scan_of_separate_nexus_files(online_project, storage):
    qt, requests = online_project
    qt.check('folder_refusal', storage)
    assert '/nexus-folder/' in {path for path, _ in requests}, (
        'The refused scan comes from the actual loopback listing of separate NeXus files'
    )


def test_legacy_online_refusal_preserves_the_usable_link(online_project):
    qt, requests = online_project
    qt.check('partial_recovery')
    assert {'/01-q.h5', '/02-good.dat'} <= {path for path, _ in requests}, (
        'Both legacy links are requested even though the earlier one cannot be read'
    )
