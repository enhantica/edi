"""Verify web folder completions, remembered origins and cold opens over loopback."""

import json
import shutil

import pytest

from tests.fixtures.online_links.http import serve_online_files
from tests.fixtures.online_links.project import digest, file_list_digest, tag_value
from tests.integration.app.online_load_host import ROOT, run_online_host

PATTERNS = {
    'run01.xye': b'20 25 5\n35 36 6\n50 49 7\n',
    'run02.xye': b'25 9 3\n40 16 4\n55 25 5\n',
}
COLLECTION = ROOT / 'tests/fixtures/online_sources/easydiffraction'


def powder_entry(name, directory, patterns):
    return {
        'id': name,
        'kind': 'data',
        'name': name,
        'files': [
            {
                'path': f'{directory}/{leaf}',
                'format': 'xye',
                'sha256': digest(body),
                'bytes': len(body),
            }
            for leaf, body in patterns.items()
        ],
    }


@pytest.fixture
def web_fixture(tmp_path, monkeypatch):
    cache = tmp_path / 'cache'
    monkeypatch.setenv('EDI_CACHE_DIR', str(cache))
    monkeypatch.setenv('NO_PROXY', '127.0.0.1')
    monkeypatch.setenv('no_proxy', '127.0.0.1')
    with serve_online_files() as (base, payloads, requests, _, _):
        extra = {
            'phase.hkl': b'1 0 0 100.0 2.0\n',
            'notes.md': b'Folder notes for the two powder patterns.\n',
        }
        for folder, contents in {
            'repeat': PATTERNS,
            'mixed': {**PATTERNS, **extra},
            'other': {'lbco.cif': (COLLECTION / 'structures/lbco.cif').read_bytes()},
        }.items():
            payloads[f'/{folder}/'] = ''.join(
                f'<a href="{name}">{name}</a>' for name in contents
            ).encode()
            payloads.update({f'/{folder}/{name}': body for name, body in contents.items()})

        payloads['/indexed/index.json'] = json.dumps({
            'schema': 'edi-data-index/1',
            'entries': [powder_entry('powder-pair', 'data', PATTERNS)],
        }).encode()
        payloads.update({f'/indexed/data/{name}': body for name, body in PATTERNS.items()})

        for path in ('index.json', 'experiments/lbco_hrpt.edi', 'structures/lbco.cif'):
            payloads[f'/experiment-index/{path}'] = (COLLECTION / path).read_bytes()
        yield base, payloads, requests, cache


def folder_host(mailbox, base, project):
    mailbox.mkdir()
    (mailbox / 'web-address-origin').write_text(base, encoding='utf-8')
    (mailbox / 'saved-project-url').write_text(project.as_uri(), encoding='utf-8')
    return run_online_host(
        mailbox,
        load_groups_only=True,
        session_type='WebFolderReopenSession',
        failure_entries=False,
    )


def test_web_folder_callback_finishes_live_on_success_and_refusal(tmp_path, web_fixture):
    base, _, requests, _ = web_fixture
    with folder_host(tmp_path / 'repeat-host', base, tmp_path / 'unused-save') as qt:
        qt.check('repeated_folder_fetch')
    paths = [path for path, _ in requests]
    assert paths.count('/repeat/') == paths.count('/missing/') == 3, (
        'Each successful and refused fetch reaches a fresh directory listing'
    )
    assert all(paths.count(f'/repeat/{name}') == 3 for name in PATTERNS), (
        'The complete file-fetch stage runs at every successful completion'
    )


@pytest.mark.parametrize('folder', ['mixed', 'indexed'])
def test_linked_web_scan_recovers_every_pattern_without_a_cache(tmp_path, web_fixture, folder):
    base, payloads, requests, cache = web_fixture
    project = tmp_path / 'linked-scan'
    with folder_host(tmp_path / 'creation', base, project) as qt:
        qt.check('save_web_scan', folder)
    saved_url = tag_value(project, '_data_source.url')
    assert saved_url == f'{base}/{folder}/', 'Saving retains the originally addressed folder URL'
    assert tag_value(project, '_data_source.file_count') == str(len(PATTERNS)), (
        'The link counts only the two authored powder patterns'
    )
    assert tag_value(project, '_data_source.digest') == file_list_digest(PATTERNS), (
        'The link digest covers the exact authored powder members'
    )
    if folder == 'indexed':
        # A scan sharing the member names and count appears before the one that was saved.
        index_path = '/indexed/index.json'
        index = json.loads(payloads[index_path])
        other = dict.fromkeys(PATTERNS, b'20 100 10\n35 121 11\n50 144 12\n')
        index['entries'].insert(0, powder_entry('other-pair', 'other', other))
        payloads[index_path] = json.dumps(index).encode()
        payloads.update({f'/indexed/other/{name}': body for name, body in other.items()})
    if cache.exists():
        shutil.rmtree(cache)
    assert not cache.exists(), 'A fresh app opens the saved project without its previous cache'
    after_save = len(requests)
    with folder_host(tmp_path / 'cold-reopen', base, project) as qt:
        qt.check('reopen_web_scan')
    cold_paths = {path for path, _ in requests[after_save:]}
    directory = '/mixed/' if folder == 'mixed' else '/indexed/data/'
    assert {directory + name for name in PATTERNS} <= cold_paths, (
        'Cold reopening fetches both original pattern bodies rather than reusing cached data'
    )
    if folder == 'indexed':
        assert '/indexed/index.json' in cold_paths, 'A cold open reads the changed index'
        assert not any(path.startswith('/indexed/other/') for path in cold_paths), (
            'Reopening skips the same-name entry with a different checksum'
        )


def test_remembered_web_folder_keeps_its_own_saved_address(tmp_path, web_fixture):
    base, _, _, _ = web_fixture
    project = tmp_path / 'remembered-scan'
    with folder_host(tmp_path / 'recall-host', base, project) as qt:
        qt.check('recall_web_scan')
    assert tag_value(project, '_data_source.url') == base + '/mixed/', (
        'The recalled scan saves the first folder URL after a later search at another address'
    )


def test_experiment_index_address_imports_its_listed_structure(tmp_path, web_fixture):
    base, _, requests, _ = web_fixture
    with folder_host(tmp_path / 'experiment-host', base, tmp_path / 'unused-save') as qt:
        qt.check('indexed_experiment')
    assert {
        '/experiment-index/index.json',
        '/experiment-index/experiments/lbco_hrpt.edi',
        '/experiment-index/structures/lbco.cif',
    } <= {path for path, _ in requests}, (
        'The index address fetches the experiment and the structure that its entry declares'
    )
