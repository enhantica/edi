"""Use the production Qt load dialog at the online file-count and byte boundaries."""

import importlib
import json
import shutil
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


@pytest.fixture
def online_dataset_host(tmp_path):
    with run_online_host(
        tmp_path / 'online-datasets',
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


def stage_series_seed(project, banks):
    series = Path(__file__).resolve().parents[3] / (
        'tests/fixtures/projects/pd-neut-tof_ncaf-wish-5bank_synthetic-100p/project'
    )
    shutil.copytree(series, project, ignore=shutil.ignore_patterns('data', 'results*.csv'))
    experiment = project / 'experiments/wish.edi'
    blocks = ('\n' + experiment.read_text()).split('\ndata_')[1:]
    assert [block.partition('\n')[0] for block in blocks] == banks, (
        'The one WISH experiment contains the five named bank blocks in their recorded order'
    )
    templates = [
        'data_' + block.split('loop_\n_data.time_of_flight\n', 1)[0].rstrip() for block in blocks
    ]
    return experiment, templates, (series / 'data' / 'p001_wish_1_10.xye').read_bytes()


def stage_read_ahead_project(tmp_path, count, bank_names, example):
    project = tmp_path / 'scan'
    if bank_names:
        experiment, templates, pattern = stage_series_seed(project, bank_names)
    else:
        original = scan_project(project, template=None)
        pattern = original[NAMES[0]]
        experiment = None
    member_names = [
        f'p{point:05}{"_" + bank if bank else ""}.xye'
        for point in range(count)
        for bank in (bank_names or [''])
    ]
    bad_name = member_names[-1] if not bank_names else ''
    different = bytes([65 if pattern[0] != 65 else 66]) + pattern[1:]
    members = {name: different if name == bad_name else pattern for name in member_names}
    checksum = file_list_digest(members)
    tags = {
        'collection_id': ENTRY,
        'digest': checksum,
        'bytes': sum(map(len, members.values())),
        'file_count': len(members),
    }
    if experiment is None:
        link_experiment(project, **tags)
    else:
        tags['file_name'] = member_names[0]
        templates[0] += '\n\n' + '\n'.join(
            f'_data_source.{key} {value}' for key, value in tags.items()
        )
        experiment.write_text('\n\n'.join(templates) + '\n')
    entries = [
        {
            'id': ENTRY,
            'kind': 'data',
            'name': 'Linked test scan',
            'files': [
                {
                    'path': f'data/{name}',
                    'format': 'xye',
                    'sha256': digest(body),
                    'bytes': len(body),
                }
                for name, body in sorted(members.items())
            ],
        }
    ]
    archive = tmp_path / 'scan.zip'
    # This catalogue entry is served by the collection, outside the compiled-in lesson starts.
    example_id = 'pd-neut-cwl_cosio-d20_scan-213f' if example else None
    if example_id:
        with zipfile.ZipFile(archive, 'w') as bundle:
            for path in project.rglob('*.edi'):
                bundle.write(path, path.relative_to(project))
        entries.append({
            'id': example_id,
            'kind': 'project',
            'name': 'Linked test scan example',
            'files': [
                {
                    'path': 'projects/scan.zip',
                    'format': 'zip',
                    'sha256': digest(archive.read_bytes()),
                    'bytes': archive.stat().st_size,
                }
            ],
        })
    path = tmp_path / 'member.xye'
    path.write_bytes(pattern)
    return {
        'project': project.as_uri(),
        'archive': archive.as_uri() if example_id else None,
        'exampleId': example_id,
        'index': {'schema': 'edi-data-index/1', 'entries': entries},
        'pattern': path.as_uri(),
        'count': count,
        'banks': bank_names,
        'focus': [name for name in member_names if name.startswith(f'p{count // 2:05}')],
        'bad': bad_name,
        'first': sorted(member_names)[: len(bank_names) or 1],
        'checksum': checksum,
    }


def check_linked_scan_host(tmp_path, monkeypatch, fixture):
    cache = tmp_path / 'cache'
    monkeypatch.setenv('EDI_CACHE_DIR', str(cache))
    fixture['cache'] = (cache / 'data' / fixture['checksum']).as_uri()
    with run_online_host(
        tmp_path / 'host',
        failure_entries=False,
        offline_http=True,
        session_type='OnlineLinkDatasetSession',
    ) as host:
        (host.mailbox / 'online-link.json').write_text(json.dumps(fixture))
        host.check('linked_read_ahead')


@pytest.mark.parametrize(
    'vehicle', ['213-open', '213-progress', '44000-example', 'five-bank-points']
)
def test_linked_scan_read_ahead_and_priority(tmp_path, monkeypatch, vehicle):
    banks = (
        ['wish_1_10', 'wish_2_9', 'wish_3_8', 'wish_4_7', 'wish_5_6']
        if vehicle == ('five-bank-points')
        else []
    )
    count = {
        '213-open': 213,
        '213-progress': 213,
        '44000-example': 44_000,
        'five-bank-points': 11,
    }[vehicle]
    fixture = stage_read_ahead_project(tmp_path, count, banks, vehicle == '44000-example')
    fixture['progress'] = vehicle == '213-progress'
    if vehicle == '213-open':
        overlap = tmp_path / 'overlap'
        overlap.mkdir()
        held = stage_read_ahead_project(overlap, 11, [], False)
        held['stopOwnership'] = True
        check_linked_scan_host(overlap, monkeypatch, held)
    check_linked_scan_host(tmp_path, monkeypatch, fixture)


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
