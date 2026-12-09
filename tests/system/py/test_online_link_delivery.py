"""Fit over an actual served index and verify the cache and results at the filesystem boundary."""

import csv
import gzip
import importlib
import json
import os
import subprocess
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import pytest

from tests.fixtures.online_links.project import (
    ENTRY,
    FIXTURE,
    NAMES,
    SCAN,
    digest,
    file_list_digest,
    link_experiment,
    scan_project,
    write_members,
)

INDEX = '/index.json'
BLOCK_BYTES = 4_194_304
SERIES_BYTES = 10_485_765


@pytest.fixture
def host():
    payloads = {}
    requests = []
    faults = {}
    offline = threading.Event()

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            requests.append((self.path, self.headers.get('Range')))
            if offline.is_set():
                self.send_error(503)
                return
            body = payloads.get(self.path)
            if body is None:
                self.send_error(404)
                return
            mode = faults.get(self.path)
            reply_range = self.headers.get('Range')
            if reply_range and mode in {'ranges', 'wrong-range', 'bad-block'}:
                start, end = map(int, reply_range.removeprefix('bytes=').split('-'))
                if mode == 'wrong-range':
                    end -= 1
                length = len(body)
                body = body[start : end + 1]
                if mode == 'bad-block':
                    body = bytes([body[0] ^ 1]) + body[1:]
                self.send_response(206)
                self.send_header('Content-Range', f'bytes {start}-{end}/{length}')
            else:
                self.send_response(200)
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            if faults.get(self.path) == 'interrupt':
                body = body[: len(body) // 2]
            self.wfile.write(body)

        def log_message(self, _format, *_args):
            pass

    with ThreadingHTTPServer(('127.0.0.1', 0), Handler) as server:
        worker = threading.Thread(target=server.serve_forever, kwargs={'poll_interval': 0.02})
        worker.start()
        try:
            yield f'http://127.0.0.1:{server.server_port}', payloads, requests, faults, offline
        finally:
            server.shutdown()
            worker.join()


def serve_scan(payloads, files):
    entry = {
        'id': ENTRY,
        'kind': 'data',
        'name': 'D20 fixture scan',
        'files': [
            {'path': f'data/{name}', 'format': 'xye', 'sha256': digest(body), 'bytes': len(body)}
            for name, body in files.items()
        ],
    }
    payloads[INDEX] = json.dumps({'schema': 'edi-data-index/1', 'entries': [entry]}).encode()
    payloads.update({f'/data/{name}': body for name, body in files.items()})


def linked_scan(tmp_path, monkeypatch, host, **config):
    url, payloads, _, _, _ = host
    monkeypatch.setenv('NO_PROXY', '127.0.0.1')
    monkeypatch.setenv('no_proxy', '127.0.0.1')
    monkeypatch.setenv('EDI_COLLECTION', url)
    cache = tmp_path / 'cache'
    monkeypatch.setenv('EDI_CACHE_DIR', str(cache))
    source = tmp_path / 'source'
    files = scan_project(source, **config)
    serve_scan(payloads, files)
    checksum = file_list_digest(files)
    link_experiment(
        source,
        collection_id=ENTRY,
        digest=checksum,
        bytes=sum(map(len, files.values())),
        file_count=3,
    )
    return source, cache / 'data' / checksum, files


def edi():
    return importlib.import_module('edi')


def result_names(project):
    with (project / 'analysis/results.csv').open(newline='') as stream:
        return [Path(row['file_path']).name for row in csv.DictReader(stream)]


def test_recorded_collection_entries_replay_the_published_file_records(host):
    url, payloads, requests, _, _ = host
    recording = json.loads((FIXTURE / 'collection.json').read_text())
    payloads[INDEX] = json.dumps(recording['index']).encode()
    collection = edi().load_collection(url)
    assert requests == [(INDEX, None)], 'Collection index replay uses the recorded index endpoint'
    for entry in recording['index']['entries']:
        result = collection.find(entry['id'])
        assert result is not None, 'A published collection id resolves from the recorded index'
        assert result['files'] == entry['files'], (
            'Preserve the paths, sizes and digests from edi-data'
        )


def test_list_digest_commits_to_bytewise_sorted_names_and_content():
    assert file_list_digest({'p002.xye': b'2\n', 'p001.xye': b'1\n'}) == (
        '54deeb33adc76c5ea3418ffaa9a22910242ac985289cabd6a5292eb34aba4bb8'
    ), 'The reference uses SHA-256 of UTF-8 name, tab, member SHA-256 and newline'


@pytest.mark.parametrize('reverse', [False, True])
def test_linked_fit_uses_only_verified_members_and_warm_cache(
    tmp_path, monkeypatch, host, reverse
):
    source, cached, files = linked_scan(tmp_path, monkeypatch, host, reverse=reverse)
    _, _, requests, _, offline = host

    offline.set()
    opened = edi().Project.load(source)
    resaved = tmp_path / 'cold'
    opened.save_as(resaved)
    assert requests == [], 'Cold open and readback do not request the index or a template member'
    assert not cached.exists(), 'Cold open does not publish cache data'
    with pytest.raises(
        (ValueError, RuntimeError), match=r'(?i)unavailable|not found|offline|download'
    ):
        opened.analysis.fit(verbosity='off')
    results_path = 'analysis/results.csv'
    assert not (resaved / results_path).exists(), 'No fit rows are written on a cold miss'
    assert not (source / results_path).exists(), 'Save as leaves the original project untouched'

    offline.clear()
    requests.clear()
    opened.analysis.fit(verbosity='off')
    expected = list(reversed(NAMES) if reverse else NAMES)
    assert result_names(resaved) == expected, 'The scan follows bytewise order and reverse'
    assert not (source / results_path).exists(), 'The fit writes to the project moved by Save as'
    assert {path.name: path.read_bytes() for path in cached.iterdir()} == files, (
        'A successful fetch publishes exactly the verified member bodies under the list digest'
    )
    assert all((f'/data/{name}', None) in requests for name in NAMES), (
        'The first fit obtains each independently identified scan member'
    )

    (resaved / results_path).unlink()
    offline.set()
    requests.clear()
    edi().Project.load(resaved).analysis.fit(verbosity='off')
    assert requests == [], 'A verified warm cache supplies the same fit without network requests'
    assert result_names(resaved) == expected, 'Offline results match the verified online order'

    (resaved / results_path).unlink()
    (cached / 'junk.xye').write_bytes(files[NAMES[0]])
    edi().Project.load(resaved).analysis.fit(verbosity='off')
    assert requests == [], 'An extra cache file does not require the verified members again'
    assert result_names(resaved) == expected, 'An unexpected cache file cannot become a scan point'
    assert not (cached / 'junk.xye').exists(), (
        'The cache folder is restricted to the verified list'
    )


@pytest.mark.parametrize(
    'failure', ['changed-body', 'interrupted', 'unselected', 'missing-template']
)
def test_linked_fit_refuses_an_invalid_member_before_fitting(tmp_path, monkeypatch, host, failure):
    config = {}
    if failure == 'unselected':
        config = {'pattern': 'p002.xy?'}
    if failure == 'missing-template':
        config = {'template': 'p009.xye'}
    source, cached, files = linked_scan(tmp_path, monkeypatch, host, **config)
    _, payloads, _, faults, _ = host
    name = NAMES[-1]
    diagnostic = name
    if failure == 'unselected':
        diagnostic = r'p001\.xye'
    if failure == 'changed-body':
        original = files[name]
        payloads[f'/data/{name}'] = bytes([original[0] ^ 1]) + original[1:]
        diagnostic = rf'(?is)(?=.*{name})(?=.*(?:checksum|digest|sha.?256))'
    if failure == 'interrupted':
        faults[f'/data/{name}'] = 'interrupt'
    if failure == 'missing-template':
        diagnostic = r'p009\.xye'

    opened = edi().Project.load(source)
    with pytest.raises((ValueError, RuntimeError), match=diagnostic):
        opened.analysis.fit(verbosity='off')
    assert not (source / 'analysis/results.csv').exists(), (
        'An invalid source or selection must be refused before writing fit results'
    )
    if failure in {'changed-body', 'interrupted'}:
        assert not (cached / name).exists(), (
            'A failed body is never published as a verified member'
        )
    opened.save_as(tmp_path / 'still-open')


def test_corrupted_warm_cache_cannot_supply_fit_inputs(tmp_path, monkeypatch, host):
    source, cached, files = linked_scan(tmp_path, monkeypatch, host)
    _, _, _, _, offline = host
    edi().Project.load(source).analysis.fit(verbosity='off')
    (source / 'analysis/results.csv').unlink()
    (cached / NAMES[1]).write_bytes(b'x' * len(files[NAMES[1]]))
    offline.set()
    opened = edi().Project.load(source)
    with pytest.raises((ValueError, RuntimeError), match=r'p002\.xye'):
        opened.analysis.fit(verbosity='off')
    assert not (source / 'analysis/results.csv').exists(), (
        'An offline fit cannot substitute a corrupted cached member'
    )
    assert not (cached / NAMES[1]).exists(), 'Corrupted bytes are removed from the verified cache'


@pytest.mark.parametrize('command', ['native', 'python'])
def test_cli_fits_the_same_fixture_members(tmp_path, monkeypatch, host, command):
    source, _, _ = linked_scan(tmp_path, monkeypatch, host)
    prefix = [sys.executable, '-m', 'edi']
    if command == 'native':
        root = Path(__file__).resolve().parents[3]
        name = 'easydiffraction.exe' if os.name == 'nt' else 'easydiffraction'
        paths = (
            os.environ.get('EDI_CLI_EXECUTABLE'),
            root / 'build/ci-consumer/cli' / name,
            root / 'build/ci/cli' / name,
        )
        cli = next((Path(path) for path in paths if path and Path(path).is_file()), None)
        assert cli is not None, 'The fixture exercises the standalone command built by the runner'
        prefix = [str(cli)]
    outcome = subprocess.run(
        [*prefix, 'fit', str(source), '--cores', '1', '--verbosity', 'off'],
        capture_output=True,
        text=True,
        timeout=20,
        check=False,
    )
    assert outcome.returncode == 0, (
        'The normal CLI prepares and fits the verified source: ' + outcome.stderr
    )
    assert result_names(source) == list(NAMES), 'CLI output records every verified member in order'


def test_unordered_index_cannot_supply_a_linked_scan(tmp_path, monkeypatch, host):
    source, _, files = linked_scan(tmp_path, monkeypatch, host)
    _, payloads, _, _, _ = host
    serve_scan(payloads, dict(reversed(list(files.items()))))
    with pytest.raises((ValueError, RuntimeError), match=r'(?i)order|p003\.xye|p001\.xye'):
        edi().load_collection(host[0])
    opened = edi().Project.load(source)
    with pytest.raises((ValueError, RuntimeError), match=r'(?i)order|p003\.xye|p001\.xye'):
        opened.analysis.fit(verbosity='off')
    assert not (source / 'analysis/results.csv').exists(), (
        'Index entry order must be validated before fitted rows can be published'
    )


@pytest.mark.parametrize('bad_sidecar', [False, True])
def test_unbound_hdf5_link_uses_only_a_verified_whole_file(
    tmp_path, monkeypatch, host, bad_sidecar
):
    url, payloads, requests, _, _ = host
    source = tmp_path / 'source'
    scan_project(source, template='00000')
    body = (FIXTURE / 'series.h5').read_bytes()
    payloads['/series.h5'] = body
    tags = {}
    if bad_sidecar:
        payloads['/series.h5.blocks'] = b'from another source\n'
        tags['blocks_digest'] = digest(b'the original block table')
    link_experiment(
        source,
        url=f'{url}/series.h5',
        digest=digest(body),
        bytes=len(body),
        member='/entry/data/I',
        **tags,
    )
    monkeypatch.setenv('EDI_CACHE_DIR', str(tmp_path / 'cache'))
    project = edi().Project.load(source)
    finished = []
    project.analysis.fit(
        on_file_complete=finished.append,
        should_cancel=lambda: bool(finished),
        verbosity='off',
    )
    assert [point.file_name for point in finished] == ['00000'], (
        'The whole-file fallback supplies the first key at the five-digit series width'
    )
    assert requests.count(('/series.h5', None)) == 1, (
        'The desktop fallback performs one full file read and checks its saved identity'
    )
    assert all(header is None for path, header in requests if path == '/series.h5'), (
        'Absent or unbound sidecars never authorize a ranged response'
    )


def test_copied_scan_and_zip_remain_fittable_without_cache(tmp_path, monkeypatch):
    folder = tmp_path / 'copied'
    cache = tmp_path / 'unavailable-cache'
    monkeypatch.setenv('EDI_CACHE_DIR', str(cache))
    monkeypatch.setenv('EDI_COLLECTION', str(tmp_path / 'unavailable-source'))
    files = scan_project(folder)
    write_members(folder, files)
    opened = edi().Project.load(folder)
    archive = tmp_path / 'independent.zip'
    opened.export_zip(archive)
    opened.analysis.fit(verbosity='off')
    assert result_names(folder) == list(NAMES), 'An ordinary copied scan requires no online input'
    restored = edi().Project.load(archive)
    completed = []
    restored.analysis.fit(on_file_complete=completed.append, verbosity='off')
    assert [Path(point.file_name).name for point in completed] == list(NAMES), (
        'An independently opened copied archive fits the same complete list offline'
    )
    assert not cache.exists(), 'Both copied routes leave the isolated online cache unused'


def block_table(body):
    hashes = [
        digest(body[index : index + BLOCK_BYTES]) for index in range(0, len(body), BLOCK_BYTES)
    ]
    header = f'{len(body)} {digest(body)} {BLOCK_BYTES}'
    return ('\n'.join(['edi-blocks/1', header, *hashes]) + '\n').encode()


@pytest.mark.parametrize('mode', ['ranges', 'no-ranges', 'wrong-range', 'bad-block'])
def test_linked_hdf5_reads_verified_blocks_or_falls_back_to_whole_file(
    tmp_path, monkeypatch, host, mode
):
    url, payloads, requests, faults, _ = host
    source = tmp_path / 'source'
    scan_project(source, template='00000')
    # HDF5 object headers and the first signal chunk are below the first 4 MiB boundary.
    # Trailing padding lets the server detect a caller that unnecessarily reads the whole file.
    body = (FIXTURE / 'series.h5').read_bytes().ljust(SERIES_BYTES, b'\x00')
    table = block_table(body)
    payloads.update({'/series.h5': body, '/series.h5.blocks': table})
    faults['/series.h5'] = mode
    link_experiment(
        source,
        url=f'{url}/series.h5',
        digest=digest(body),
        bytes=len(body),
        member='/entry/data/I',
        blocks_digest=digest(table),
    )
    monkeypatch.setenv('EDI_CACHE_DIR', str(tmp_path / 'cache'))
    project = edi().Project.load(source)
    finished = []

    def fit_first():
        project.analysis.fit(
            on_file_complete=finished.append,
            should_cancel=lambda: bool(finished),
            verbosity='off',
        )

    if mode == 'bad-block':
        with pytest.raises((ValueError, RuntimeError), match=r'(?i)digest|checksum|sha.?256'):
            fit_first()
        assert not finished, 'The changed block is refused before a requested point can be fitted'
    else:
        fit_first()
        assert len(finished) == 1, 'The verified source reaches the real scan fit'

    data_headers = [header for path, header in requests if path == '/series.h5']
    expected = ['bytes=0-4194303']
    if mode in {'no-ranges', 'wrong-range'}:
        expected.append(None)
    assert data_headers == expected, (
        'Read the aligned block and use a checked full-file fallback when required'
    )


@pytest.mark.parametrize(
    ('reverse', 'indices'),
    [(False, [0, 1, 2]), (True, [10_002, 10_001, 10_000])],
    ids=['forward', 'reverse'],
)
def test_danmax_fit_reports_numeric_pattern_order(tmp_path, reverse, indices):
    source = tmp_path / 'project'
    scan_project(source, template=None, reverse=reverse)
    name = 'danmax-series.h5'
    body = gzip.decompress((FIXTURE / f'{name}.gz').read_bytes())
    member = source / SCAN / name
    member.parent.mkdir(parents=True)
    member.write_bytes(body)
    link_experiment(
        source, path=f'{SCAN}/{name}', digest=digest(body), member='/entry/integrated/I'
    )
    finished = []
    edi().Project.load(source).analysis.fit(
        on_file_complete=finished.append,
        should_cancel=lambda: len(finished) >= len(indices),
        verbosity='off',
    )
    expected = [f'{member.stem}_{index}' for index in indices]
    assert [point.file_name for point in finished] == expected, (
        'Completed scan points keep their unpadded source names in numeric scan order'
    )
    assert result_names(source) == expected, 'The published results keep the fitted point order'


def test_danmax_fit_reads_selected_signal_chunks_without_fetching_unselected_row(
    tmp_path, monkeypatch, host
):
    url, payloads, requests, faults, _ = host
    source = tmp_path / 'project'
    stem = 'danmax-series'
    scan_project(source, template=None, pattern=f'{stem}_?')
    path = f'/{stem}.h5'
    body = gzip.decompress((FIXTURE / f'{stem}.h5.gz').read_bytes())
    table = block_table(body)
    payloads.update({path: body, f'{path}.blocks': table})
    faults[path] = 'ranges'
    link_experiment(
        source,
        url=f'{url}{path}',
        digest=digest(body),
        bytes=len(body),
        member='/entry/integrated/I',
        blocks_digest=digest(table),
    )
    monkeypatch.setenv('EDI_CACHE_DIR', str(tmp_path / 'cache'))
    finished = []
    edi().Project.load(source).analysis.fit(
        on_file_complete=finished.append,
        verbosity='off',
    )
    data_headers = [header for request, header in requests if request == path]
    # The fixture writer places a real unselected chunk between the two needed blocks.
    assert data_headers == [
        f'bytes=0-{BLOCK_BYTES - 1}',
        f'bytes={2 * BLOCK_BYTES}-{len(body) - 1}',
    ], 'The fit fetches both needed blocks and leaves the block with the unselected row unread'
    assert [point.file_name for point in finished] == [f'{stem}_{index}' for index in range(3)], (
        'Only the three populated, single-digit points reach the sequential fit'
    )


def test_legacy_flat_collection_cache_is_migrated_without_an_online_fetch(
    tmp_path, monkeypatch, host
):
    url, payloads, requests, _, offline = host
    source = tmp_path / 'source'
    members = scan_project(source, template=None)
    (source / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 2\n_fitting_mode.type single\n_minimizer.max_iterations 1\n'
    )
    name = NAMES[0]
    body = members[name]
    checksum = digest(body)
    entry = {
        'id': ENTRY,
        'kind': 'data',
        'name': 'D20 fixture pattern',
        'files': [
            {'path': f'data/{name}', 'format': 'xye', 'sha256': checksum, 'bytes': len(body)}
        ],
    }
    payloads[INDEX] = json.dumps({'schema': 'edi-data-index/1', 'entries': [entry]}).encode()
    link_experiment(source, collection_id=ENTRY, digest=checksum)

    cache = tmp_path / 'cache'
    old = cache / 'collection' / f'{checksum}-{name}'
    old.parent.mkdir(parents=True)
    old.write_bytes(body)
    monkeypatch.setenv('EDI_CACHE_DIR', str(cache))
    monkeypatch.setenv('EDI_COLLECTION', url)
    offline.set()

    project = edi().Project.load(source)
    project.analysis.fit(verbosity='off')
    assert requests == [], 'The legacy cache supplies the known bytes without a network request'
    assert not old.exists(), 'A validated legacy cache entry is moved out of the flat namespace'
    migrated = [path for path in (cache / 'data' / checksum).iterdir() if path.is_file()]
    assert [path.read_bytes() for path in migrated] == [body], (
        'Migration publishes the exact independently checksummed data in the shared cache'
    )


def test_saved_list_identity_rejects_an_individually_valid_index(tmp_path, monkeypatch, host):
    source, _, files = linked_scan(tmp_path, monkeypatch, host)
    experiment = source / 'experiments/d20.edi'
    original = file_list_digest(files)
    experiment.write_text(experiment.read_text().replace(original, 'a' * 64))
    opened = edi().Project.load(source)
    with pytest.raises((ValueError, RuntimeError), match=r'(?i)digest|checksum|sha.?256'):
        opened.analysis.fit(verbosity='off')
    assert not (source / 'analysis/results.csv').exists(), (
        'Correct per-file hashes do not authorize a list that differs from the saved identity'
    )
