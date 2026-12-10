"""Exercise the two web entry points and address delivery over loopback HTTP."""

import pytest

from tests.fixtures.online_links.http import serve_online_files
from tests.fixtures.online_links.project import FIXTURE
from tests.integration.app.online_load_host import run_online_host

KINDS = ('structure', 'experiment', 'data')
SUFFIXES = {'structure': 'cif', 'experiment': 'edi', 'data': 'xye'}
FILES = ('run01.xye', 'run02.xye', 'run03.xye')
STORAGE_CHOICES = ('linked-all', 'copied-all', 'linked-first', 'copied-first')


@pytest.fixture(scope='module')
def address_host(tmp_path_factory):
    with (
        serve_online_files() as (origin, payloads, requests, _, _),
        pytest.MonkeyPatch.context() as environment,
    ):
        environment.setenv('NO_PROXY', '127.0.0.1')
        environment.setenv('no_proxy', '127.0.0.1')
        series = (FIXTURE / 'series_two_theta.h5').read_bytes()
        for choice in STORAGE_CHOICES:
            payloads[f'/{choice}/series_two_theta.h5'] = series
        payloads['/folder/'] = '\n'.join(f'<a href="{name}">{name}</a>' for name in FILES).encode()
        for index, name in enumerate(FILES):
            payloads[f'/folder/{name}'] = f'20 {100 + index} 1\n30 20 1\n40 30 1\n'.encode()
        mailbox = tmp_path_factory.mktemp('web-address-dialog')
        (mailbox / 'web-address-origin').write_text(origin, encoding='utf-8')
        with run_online_host(
            mailbox,
            load_groups_only=True,
            session_type='WebAddressSession',
            failure_entries=False,
        ) as qt:
            yield qt, requests


@pytest.mark.parametrize('kind', KINDS)
def test_online_database_has_only_collection_sources(address_host, kind):
    qt, _ = address_host
    qt.check('database', kind)


@pytest.mark.parametrize('kind', KINDS)
def test_wrong_web_address_stays_visible_with_inline_reason(address_host, kind):
    qt, requests = address_host
    qt.check('wrong_address', kind)
    assert (f'/missing.{SUFFIXES[kind]}', None) in requests, (
        'The inline reason must come from the server receiving the exact missing file address'
    )


@pytest.mark.parametrize('choice', STORAGE_CHOICES)
def test_web_patterns_keep_the_first_storage_answer(address_host, choice):
    qt, requests = address_host
    received = len(requests)
    qt.check('series', choice)
    assert any(path == f'/{choice}/series_two_theta.h5' for path, _ in requests[received:]), (
        'The pattern dialog is driven by the downloaded NeXus data during this request'
    )


def test_web_folder_asks_how_to_load_its_files(address_host):
    qt, requests = address_host
    qt.check('measured_folder')
    assert {(f'/folder/{name}', None) for name in FILES}.issubset(requests), (
        'The folder question follows the download of every file advertised in the listing'
    )
