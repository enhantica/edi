"""Verify web folder completions, remembered origins and cold opens over loopback."""

import json
import os
import shutil
import threading
from pathlib import Path, PurePosixPath
from zipfile import ZipFile

import gemmi
import pytest

from tests.fixtures.online_links.http import serve_online_files
from tests.fixtures.online_links.project import (
    FIXTURE,
    SCAN,
    cubic_lbco,
    digest,
    file_list_digest,
    link_experiment,
    scan_project,
    tag_value,
)
from tests.integration.app.online_load_host import ROOT, run_online_host
from tests.system.app.test_gsas_measured_refusal import bank_file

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
            'legacy-mixed': {**PATTERNS, 'extra.nxs': (FIXTURE / 'centres.h5').read_bytes()},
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


def folder_host(
    mailbox, base, project, *, collection=None, collection_url=None, full_window=False
):
    mailbox.mkdir(exist_ok=True)
    (mailbox / 'web-address-origin').write_text(base, encoding='utf-8')
    (mailbox / 'saved-project-url').write_text(project.as_uri(), encoding='utf-8')
    return run_online_host(
        mailbox,
        load_groups_only=not full_window,
        session_type='WebFolderReopenSession',
        failure_entries=False,
        collection_root=collection,
        collection_url=collection_url,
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


def saved_scan_link(project):
    if project.is_dir():
        files = list((project / 'experiments').glob('*.edi'))
        assert len(files) == 1, 'A saved scan has one experiment declaration for its template'
        block = gemmi.cif.read_file(str(files[0])).sole_block()
    else:
        with ZipFile(project) as archive:
            files = [
                member
                for member in map(PurePosixPath, archive.namelist())
                if member.parent.name == 'experiments' and member.suffix == '.edi'
            ]
            assert len(files) == 1, 'The saved archive has one experiment declaration for its scan'
            block = gemmi.cif.read_string(archive.read(files[0].as_posix()).decode()).sole_block()
    return {key: values[0] for key, values in block.get_mmcif_category('_data_source.').items()}


def check_original_scan_link(link, route, base, series):
    if route == 'nexus':
        checksum = digest(series)
        table = f'edi-blocks/1\n{len(series)} {checksum} 4194304\n{checksum}\n'
        assert (
            link['url'] == base + '/series_two_theta.h5' and link['member'] == '/entry/data/I'
        ), 'The original declaration identifies the exact web file and NeXus signal'
        assert link['digest'] == checksum and link['bytes'] == str(len(series)), (
            'The original web link records the independently measured file size and digest'
        )
        assert link['blocks'].strip().splitlines() == table.splitlines(), (
            'The saved block table independently matches the single authored block'
        )
        assert link['blocks_digest'] == digest(table.encode()), (
            'The original link binds the exact table bytes'
        )
    else:
        identity = ('url', base + '/mixed/') if route == 'web' else ('collection_id', 'undo-scan')
        assert link[identity[0]] == identity[1], (
            'The scan keeps the selected folder or database entry'
        )
        assert link['digest'] == file_list_digest(PATTERNS) and link['file_count'] == '2', (
            'The original link binds the names and bytes of both authored patterns'
        )


def test_cold_nexus_download_keeps_each_pattern(tmp_path, web_fixture):
    base, payloads, requests, cache = web_fixture
    leaf = 'series_two_theta.h5'
    series = (FIXTURE / leaf).read_bytes()
    payloads[f'/{leaf}'] = series
    project = tmp_path / 'block-linked-nexus'
    with folder_host(tmp_path / 'creation', base, project) as qt:
        qt.check('save_block_linked_nexus')
    check_original_scan_link(saved_scan_link(project), 'nexus', base, series)

    shutil.rmtree(cache)
    downloaded = cache / 'data' / digest(series)
    before_open = len(requests)
    with folder_host(tmp_path / 'cold-reopen', base, project, full_window=True) as qt:
        download_address = qt.mailbox / 'downloaded-file-directory'
        download_address.write_text(downloaded.as_uri(), encoding='utf-8')
        qt.check('download_block_linked_nexus')
    assert any(path == f'/{leaf}' and span for path, span in requests[before_open:]), (
        'The cold scan actually reads verified blocks before Download'
    )
    assert (downloaded / leaf).read_bytes() == series, (
        'Download preserves the exact bytes supplied by the linked source'
    )


def check_remote_organization(qt, route):
    source = 'database' if route == 'database' else 'address'
    checks = [('online_add_intent', f'{source}-{size}') for size in ('one', 'many')]
    if source == 'database':
        checks.append(('database_separate', ''))
    failures = []
    for case, state in checks:
        try:
            qt.check(case, state)
        except AssertionError as error:
            failures.append(str(error))
    assert not failures, (
        'The remote source retains its requested load organization and target: '
        + '\n'.join(failures)
    )


@pytest.mark.parametrize('route', ['nexus', 'web', 'database'])
def test_undo_save_as_copy_restores_the_complete_link(tmp_path, web_fixture, route):
    tmp_path = tmp_path.resolve()
    base, payloads, requests, cache = web_fixture
    collection = base + '/undo-database/'
    series_path = '/series_two_theta.h5'
    series = (FIXTURE / series_path.lstrip('/')).read_bytes()
    payloads[series_path] = series
    payloads['/undo-database/index.json'] = json.dumps({
        'schema': 'edi-data-index/1',
        'entries': [
            powder_entry('undo-scan', 'data', PATTERNS),
            powder_entry('undo-one', 'data', {'run01.xye': PATTERNS['run01.xye']}),
        ],
    }).encode()
    payloads.update({f'/undo-database/data/{leaf}': body for leaf, body in PATTERNS.items()})

    original = tmp_path / 'original-link'
    copied = tmp_path / 'saved-as'
    with folder_host(tmp_path / 'editing', base, original, collection_url=collection) as qt:
        (qt.mailbox / 'copied-project-url').write_text(copied.as_uri(), encoding='utf-8')
        qt.check('save_linked_scan_as_copy', route)
        link = saved_scan_link(original)
        check_original_scan_link(link, route, base, series)
        assert_local_scan_members(
            copied, {'series_two_theta.h5': series} if route == 'nexus' else PATTERNS
        )
        baseline = copy_scan_cell(qt)
        qt.check('undo_linked_scan_copy')
    assert saved_scan_link(original) == link, 'The independently saved original link stays exact'
    assert_local_scan_members(
        copied, {'series_two_theta.h5': series} if route == 'nexus' else PATTERNS
    )
    for tag in ('_sequential_fit.template_file', '_sequential_fit.file_pattern'):
        assert tag_value(copied, tag) == tag_value(original, tag), (
            'Undo preserves the saved scan template and its file selection'
        )

    shutil.rmtree(cache)
    if route == 'nexus':
        members = {series_path}
    else:
        directory = '/mixed/' if route == 'web' else '/undo-database/data/'
        members = {directory + leaf for leaf in PATTERNS}
    before_open = len(requests)
    with folder_host(
        tmp_path / 'cold-link',
        base,
        original,
        collection_url=collection,
        full_window=True,
    ) as qt:
        check_cold_scan(qt, route, cell=baseline, local=False)
        if route != 'nexus':
            check_remote_organization(qt, route)
    assert members <= {path for path, _ in requests[before_open:]}, (
        'Cold opening the original link reads every authored data member from the source'
    )

    shutil.rmtree(cache)
    payloads.clear()  # The source cannot supply any data to the saved copy.
    before_open = len(requests)
    with folder_host(
        tmp_path / 'offline-copy-host', base, copied, collection_url=collection
    ) as qt:
        check_cold_scan(qt, route, cell=baseline, local=True)
    assert not members & {path for path, _ in requests[before_open:]}, (
        'The copied scan reads every pattern without a request to its data source'
    )


def copy_scan_cell(host):
    return float((host.mailbox / 'before-copy-cell.txt').read_text())


def check_cold_scan(host, route, *, cell, local):
    (host.mailbox / 'reopen-scan.json').write_text(
        json.dumps({'cell': cell, 'local': local}), encoding='utf-8'
    )
    host.check('reopen_scan_after_copy_undo', route)


def assert_local_scan_members(project, expected):
    assert not {'url', 'collection_id'} & saved_scan_link(project).keys(), (
        'The copied project declares neither a web URL nor a collection ID'
    )
    if project.is_dir():
        members = {
            PurePosixPath(path.as_posix()): body for path, body in project_bytes(project).items()
        }
    else:
        with ZipFile(project) as archive:
            members = {PurePosixPath(name): archive.read(name) for name in archive.namelist()}
    for name, body in expected.items():
        copies = [value for path, value in members.items() if path.name == name]
        assert copies == [body], (
            f'The project or archive keeps exactly one byte-exact local copy of {name}'
        )


def project_bytes(project):
    if project.is_file():
        return project.read_bytes()
    return {
        path.relative_to(project): path.read_bytes()
        for path in project.rglob('*')
        if path.is_file()
    }


def stage_relative_scan(project, source):
    scan_project(project, template='run01.xye', pattern='*.xye')
    source.mkdir(parents=True)
    for leaf, body in PATTERNS.items():
        (source / leaf).write_bytes(body)
    analysis = project / 'analysis/analysis.edi'
    relative = Path(os.path.relpath(source, project)).as_posix()
    analysis.write_text(
        analysis.read_text().replace(
            f'_sequential_fit.data_dir {SCAN}', f'_sequential_fit.data_dir {relative}'
        )
    )


@pytest.mark.parametrize('mode', ['web-folder', 'web-archive', 'relative-folder', 'in-place'])
def test_undo_copy_save_keeps_the_last_destination(tmp_path, web_fixture, mode):
    tmp_path = tmp_path.resolve()
    base, _, requests, cache = web_fixture
    in_place = mode == 'in-place'
    archive = mode == 'web-archive'
    route = 'local' if mode == 'relative-folder' else 'web'
    original = tmp_path / 'original'
    first = original if in_place else tmp_path / ('A.zip' if archive else 'A')
    last = first if in_place else tmp_path / 'chosen' / ('B.zip' if archive else 'B')
    last.parent.mkdir(exist_ok=True)
    source = tmp_path / 'external' / 'patterns'
    if route == 'local':
        stage_relative_scan(original, source)
    with folder_host(tmp_path / 'editing-locations', base, original) as qt:
        (qt.mailbox / 'copied-project-url').write_text(first.as_uri(), encoding='utf-8')
        (qt.mailbox / 'scan-save-locations.json').write_text(
            json.dumps({
                'inPlace': in_place,
                'archive': archive,
                'next': None if in_place else last.as_uri(),
            }),
            encoding='utf-8',
        )
        qt.check('save_linked_scan_as_copy', route)
        baseline = copy_scan_cell(qt)
        first_bytes = None if in_place else project_bytes(first)
        if not in_place:
            assert first_bytes, 'The first destination contains a real saved project'
            qt.check('move_copied_scan')
        last_copied_bytes = project_bytes(last)
        assert last_copied_bytes, 'The chosen destination contains a real saved copy before Undo'
        qt.check('undo_linked_scan_copy')
    assert project_bytes(last) != last_copied_bytes, (
        'Ordinary Save writes the undone cell edit and copied scan to the last chosen destination'
    )
    if not in_place:
        assert project_bytes(first) == first_bytes, (
            'Every byte of the first save remains unchanged'
        )
    assert_local_scan_members(last, PATTERNS)
    if route == 'local':
        assert_relative_copy_stayed_local(last, source)

    if cache.exists():
        shutil.rmtree(cache)
    assert not cache.exists(), 'A fresh process reads the last destination without the old cache'
    requests.clear()
    with folder_host(tmp_path / 'cold-last-destination', base, last) as qt:
        check_cold_scan(qt, route, cell=baseline, local=True)
    assert not {f'/mixed/{leaf}' for leaf in PATTERNS} & {path for path, _ in requests}, (
        'The fresh process reads the copied patterns without requesting the original web bodies'
    )


def assert_relative_copy_stayed_local(last, source):
    declaration = tag_value(last, '_sequential_fit.data_dir')
    assert declaration is not None and not Path(declaration).is_absolute(), (
        'The local copied scan has a project-relative path'
    )
    assert (last / declaration).resolve().is_relative_to(last.resolve()), (
        'The relative path reaches copies inside B instead of the original external folder'
    )
    for name, payload in PATTERNS.items():
        assert (source / name).read_bytes() == payload, (
            'The original external file stays unchanged when the project adopts its own copy'
        )


@pytest.mark.parametrize(
    'scenario', ['original', 'changed-text', 'gsas-neighbour', 'unreadable-group', 'no-match']
)
def test_legacy_mixed_folder_checks_the_saved_text_selection(tmp_path, web_fixture, scenario):
    base, payloads, requests, cache = web_fixture
    project = tmp_path / 'legacy-link'
    url = '/legacy-mixed/'
    patterns = PATTERNS.copy()
    pattern = '*.xye'
    unavailable = scenario in {'unreadable-group', 'no-match'}
    if scenario == 'gsas-neighbour':
        patterns['run02.dat'] = patterns.pop('run02.xye')
        payloads.pop(url + 'run02.xye')
        payloads[url + 'run02.dat'] = patterns['run02.dat']
        payloads[url + 'run.gss'] = bank_file(2).encode()
        names = [*patterns, 'run.gss', 'extra.nxs']
        payloads[url] = ''.join(f'<a href="{name}">{name}</a>' for name in names).encode()
        pattern = '*'
    if unavailable:
        # A note gives the all-text group the wrong count. Both listed HDF5 downloads return 404.
        payloads[url + 'note.txt'] = b'Background notes\n'
        names = [*patterns, 'note.txt', '00-missing.h5', '01-missing.h5']
        payloads[url] = ''.join(f'<a href="{name}">{name}</a>' for name in names).encode()
    scan_project(project, template='run01.xye', pattern=pattern)
    link_experiment(
        project,
        url=base + url,
        digest=file_list_digest(patterns),
        bytes=sum(map(len, patterns.values())),
        file_count=len(patterns),
    )
    if scenario in {'changed-text', 'no-match'}:
        # Preserve the filenames and lengths so the stored checksums must distinguish the inputs.
        payloads[url + 'run02.xye'] = patterns['run02.xye'].replace(b'25 9 3', b'25 8 3')
    assert not cache.exists(), 'The older saved scan starts without a verified cache'
    with folder_host(tmp_path / 'legacy-reopen', base, project) as qt:
        if scenario == 'no-match':
            qt.check('refuse_changed_legacy_scan', 'unreadable')
        elif scenario == 'changed-text':
            qt.check('refuse_changed_legacy_scan', 'checksum')
        elif scenario == 'gsas-neighbour':
            qt.check('reopen_web_scan', 'mixed-text')
        else:
            qt.check('reopen_web_scan')
    paths = {path for path, _ in requests}
    assert {url, *(url + leaf for leaf in patterns)} <= paths, (
        'The cold attempt checks both text files in the original mixed folder'
    )
    if scenario == 'no-match':
        assert {url + '00-missing.h5', url + '01-missing.h5'} & paths, (
            'With no matching scan, the same-count HDF5 candidate reaches a real 404'
        )
    assert tag_value(project, '_data_source.digest') == file_list_digest(patterns), (
        'An open or refused legacy link preserves the saved selection checksum'
    )


@pytest.mark.parametrize('route', ['address', 'database'])
@pytest.mark.parametrize('content', ['same', 'different'])
def test_import_experiment_keeps_and_discloses_the_existing_structure(
    tmp_path, web_fixture, route, content
):
    base, payloads, requests, _ = web_fixture
    own_length = 3.88
    own = cubic_lbco(own_length)
    # This difference survives CIF conversion to the written model.
    listed_length = own_length if content == 'same' else 3.8802
    listed = cubic_lbco(listed_length)
    collection = tmp_path / 'precision-collection'
    shutil.copytree(COLLECTION, collection)
    path = 'structures/lbco.cif'
    (collection / path).write_bytes(listed)
    index_path = collection / 'index.json'
    index = json.loads(index_path.read_bytes())
    entry = next(entry for entry in index['entries'] if entry['id'] == 'lbco')
    entry['cell'][:3] = [listed_length] * 3
    entry['files'][0].update(sha256=digest(listed), bytes=len(listed))
    index_path.write_bytes(json.dumps(index).encode())
    payloads[f'/experiment-index/{path}'] = listed
    payloads['/experiment-index/index.json'] = index_path.read_bytes()
    mailbox = tmp_path / 'existing-structure'
    mailbox.mkdir()
    (mailbox / 'held-structure.cif').write_bytes(own)
    with folder_host(mailbox, base, tmp_path / 'unused-save', collection=collection) as qt:
        qt.check('existing_structure', f'{route}-{content}')
    if route == 'address':
        assert '/experiment-index/structures/lbco.cif' in {path for path, _ in requests}, (
            'The web route compares against the structure listed in the served index'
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


@pytest.mark.parametrize('shape', ['file', 'folder'])
@pytest.mark.parametrize('outcome', ['finished', 'refused', 'cancelled'])
def test_web_download_removes_its_staging_directory(tmp_path, monkeypatch, shape, outcome):
    entered, release = threading.Event(), threading.Event()
    final = '/cleanup/02-last.cif'
    mailbox = tmp_path / 'cleanup-host'
    monkeypatch.setenv('EDI_CACHE_DIR', str(tmp_path / 'cache'))
    monkeypatch.setenv('NO_PROXY', '127.0.0.1')
    monkeypatch.setenv('no_proxy', '127.0.0.1')
    with serve_online_files(held_responses={final: (entered, release)}) as (
        base,
        payloads,
        requests,
        _,
        _,
    ):
        structure = (COLLECTION / 'structures/lbco.cif').read_bytes()
        if shape == 'folder':
            payloads['/cleanup/'] = (
                b'<a href="01-first.cif">First</a><a href="02-last.cif">Last</a>'
            )
            payloads['/cleanup/01-first.cif'] = structure
        if outcome != 'refused':
            payloads[final] = structure.replace(b'data_lbco', b'data_last', 1)
        with folder_host(mailbox, base, tmp_path / 'unused-save') as qt:
            try:
                qt.check('observe_staged_download', f'{shape}-{outcome}')
                assert entered.wait(5), (
                    'The native worker reaches the deliberately held final response'
                )
                if shape == 'folder':
                    assert ('/cleanup/01-first.cif', None) in requests, (
                        'The folder download has already read its first structure'
                    )
                if outcome == 'cancelled':
                    qt.check('cancel_staged_download')
            finally:
                release.set()
            qt.check('finish_staged_download')
        directories = json.loads((mailbox / 'download-dirs.json').read_text(encoding='utf-8'))
        assert directories and all(
            not (mailbox / 'tmp' / name).exists() for name in directories
        ), 'The host exits cleanly and every observed staging folder is gone'
