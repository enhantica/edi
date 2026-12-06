"""Use the production Qt load dialog at the online file-count and byte boundaries."""

import importlib
import json
import zipfile
from pathlib import Path

import pytest

from tests.fixtures.online_links.project import (
    ENTRY,
    NAMES,
    SCAN,
    digest,
    file_list_digest,
    link_experiment,
    scan_project,
    tag_value,
)
from tests.integration.app.online_load_host import run_online_host
from tests.system.py.test_dataset_load_contract import inputs


@pytest.fixture(scope='module')
def online_dataset_host(tmp_path_factory):
    with run_online_host(
        tmp_path_factory.mktemp('online-datasets'),
        load_groups_only=True,
        failure_entries=False,
        offline_http=True,
        session_type='OnlineLinkDatasetSession',
    ) as host:
        yield host


@pytest.mark.parametrize(
    ('count', 'size', 'copy'),
    [
        (20, 52_428_800, True),
        (21, 52_428_800, False),
        (20, 52_428_801, False),
    ],
)
def test_one_online_entry_copy_defaults(online_dataset_host, tmp_path, count, size, copy):
    record = inputs(online_dataset_host, tmp_path / 'downloaded', count, size)
    origins = [{'id': ENTRY, 'url': ''} for _ in record['files']]
    (online_dataset_host.mailbox / 'online-link.json').write_text(
        json.dumps({'origins': origins, 'copy': copy})
    )
    online_dataset_host.check('online_copy_default')


def test_app_cold_reopen_keeps_saved_scan_template(online_dataset_host, tmp_path):
    project = tmp_path / 'source'
    members = scan_project(project)
    link_experiment(
        project,
        collection_id=ENTRY,
        digest=file_list_digest(members),
        bytes=sum(map(len, members.values())),
        file_count=len(members),
    )
    (online_dataset_host.mailbox / 'online-link.json').write_text(
        json.dumps({'project': project.as_uri(), 'collectionId': ENTRY})
    )
    online_dataset_host.check('cold_online_reopen')
    declaration = {
        '_sequential_fit.data_dir': SCAN,
        '_sequential_fit.template_file': NAMES[1],
        '_data_source.collection_id': ENTRY,
        '_data_source.digest': file_list_digest(members),
        '_data_source.bytes': str(sum(map(len, members.values()))),
        '_data_source.file_count': str(len(members)),
    }
    assert {tag: tag_value(project, tag) for tag in declaration} == declaration, (
        'The saved project preserves the linked scan declaration, identity and nondefault template'
    )
    assert not (project / SCAN).exists(), 'Offline Save keeps the scan linked'
    assert not (project / 'analysis/results.csv').exists(), 'Offline Save produces no fit output'


def test_single_measured_file_has_one_working_storage_choice(tmp_path):
    with run_online_host(
        tmp_path,
        failure_entries=False,
        load_groups_only=True,
        session_type='OnlineLinkSingleSession',
    ) as host:
        host.check('single_storage_choice')
        linked = tag_value(tmp_path / 'saved', '_data_source.path')
    assert linked is not None and linked.endswith('lbco_hrpt.xye'), (
        'An explicit single-file link reaches the saved experiment instead of embedding its data'
    )


@pytest.mark.parametrize('zip_output', [False, True])
def test_app_embeds_verified_scan_members(tmp_path, monkeypatch, zip_output):
    files = tmp_path / 'collection'
    (files / 'data').mkdir(parents=True)
    source = tmp_path / 'source'
    members = scan_project(source)
    entry = {
        'id': ENTRY,
        'kind': 'data',
        'name': 'D20 fixture scan',
        'files': [
            {'path': f'data/{name}', 'format': 'xye', 'sha256': digest(body), 'bytes': len(body)}
            for name, body in members.items()
        ],
    }
    (files / 'index.json').write_text(
        json.dumps({'schema': 'edi-data-index/1', 'entries': [entry]})
    )
    for name, body in members.items():
        (files / 'data' / name).write_bytes(body)
    link_experiment(
        source,
        collection_id=ENTRY,
        digest=file_list_digest(members),
        bytes=sum(map(len, members.values())),
        file_count=len(members),
    )
    online_cache = tmp_path / 'online-cache'
    monkeypatch.setenv('EDI_CACHE_DIR', str(online_cache))
    monkeypatch.setenv('EDI_COLLECTION', str(files))
    saved = tmp_path / ('shared.zip' if zip_output else 'shared')
    with run_online_host(
        tmp_path / 'host',
        collection_root=files,
        load_groups_only=True,
        session_type='OnlineLinkDatasetSession',
        failure_entries=False,
    ) as host:
        (host.mailbox / 'online-link.json').write_text(
            json.dumps({'project': source.as_uri(), 'target': saved.as_uri(), 'zip': zip_output})
        )
        host.check('embed_scan')
    if zip_output:
        with zipfile.ZipFile(saved) as archive:
            embedded = {name: archive.read(f'{SCAN}/{name}') for name in NAMES}
            experiment = archive.read('experiments/d20.edi')
    else:
        embedded = {name: (saved / SCAN / name).read_bytes() for name in NAMES}
        experiment = (saved / 'experiments/d20.edi').read_bytes()
    assert embedded == members, 'Embedding retains each verified file byte for byte'
    assert b'_data_source.collection_id' not in experiment, (
        'The copied scan drops its remote source'
    )
    assert b'_data_source.file_count' not in experiment, (
        'The copied scan is an ordinary folder scan'
    )
    monkeypatch.setenv('EDI_CACHE_DIR', str(tmp_path / 'empty-cache'))
    monkeypatch.setenv('EDI_COLLECTION', str(tmp_path / 'unavailable-collection'))
    project = importlib.import_module('edi').Project.load(saved)
    completed = []
    project.analysis.fit(on_file_complete=completed.append, verbosity='off')
    names = [Path(point.file_name).name for point in completed]
    assert names == list(NAMES), 'The embedded scan fits every member offline with an empty cache'
