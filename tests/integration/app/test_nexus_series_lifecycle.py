"""Exercise load, Undo and saved links with a small independently generated NeXus series."""

import json
import shutil
import struct
import subprocess
import sys
import zipfile
from pathlib import Path

import pytest

from tests.integration.app.online_load_host import ROOT, run_online_host
from tests.system.py import test_online_link_delivery

loopback_host = test_online_link_delivery.host
SERIES = ROOT / 'tests/fixtures/table_widths/series/twelve-series.h5'
REPLACEMENT = SERIES.with_name('seven-series.h5')
SERIES_PATH = '/twelve-series.h5'
MIB = 1024**2


@pytest.fixture
def series_project(tmp_path):
    source = tmp_path / SERIES.name
    shutil.copyfile(SERIES, source)
    # Save As owns creation and refuses an already existing destination.
    return source, tmp_path / 'project'


def series_host(mailbox, source, project, **fields):
    mailbox.mkdir()
    (mailbox / 'series-lifecycle.json').write_text(
        json.dumps({'file': source.as_uri(), 'project': project.as_uri(), **fields})
    )
    return run_online_host(
        mailbox,
        load_groups_only=True,
        session_type='NexusSeriesLifecycleSession',
        failure_entries=False,
    )


def saved_experiment(project):
    records = sorted((project / 'experiments').glob('*.edi'))
    assert len(records) == 1, 'The saved series belongs to one template experiment'
    return records[0].read_text()


def included_series(destination):
    if destination.suffix == '.zip':
        with zipfile.ZipFile(destination) as archive:
            [member] = [name for name in archive.namelist() if name.endswith('.h5')]
            return archive.read(member)
    [member] = destination.rglob('*.h5')
    return member.read_bytes()


def test_undo_first_twelve_pattern_load_restores_an_empty_experiment(tmp_path, series_project):
    source, project = series_project
    with series_host(tmp_path / 'undo', source, project) as app:
        app.check('undo_first_series')


def process_read_bytes(pid):
    counters = Path(f'/proc/{pid}/io').read_text(encoding='ascii').splitlines()
    return int(next(line.split()[1] for line in counters if line.startswith('rchar:')))


@pytest.mark.skipif(
    sys.platform != 'linux', reason='Linux exposes per-process returned read bytes'
)
def test_save_does_not_read_all_bytes_of_a_linked_hdf5_series(tmp_path, series_project):
    source, project = series_project
    logical_size = 64 * MIB
    # The NXentry, axis and measured chunks stay at the start. Only an unbounded reader reaches the
    # sparse trailing bytes, which add no scientific data and take no physical fixture space.
    with source.open('r+b') as handle:
        handle.truncate(logical_size)
    with series_host(tmp_path / 'save', source, project) as app:
        app.check('prepare_linked_series_save')
        before = process_read_bytes(app.process.pid)
        app.check('save_linked_series')
        read_bytes = process_read_bytes(app.process.pid) - before
    record = saved_experiment(project)
    assert '_data_source.path' in record and source.name in record, (
        'A completed Save still references the external HDF5 source'
    )
    assert read_bytes < logical_size // 2, (
        f'Save may read the series metadata and requested pattern, but must bypass the full '
        f'{logical_size}-byte linked input. The app read {read_bytes} bytes.'
    )


@pytest.mark.parametrize('format', ['folder', 'archive'])
def test_save_as_copies_a_local_hdf5_series_and_reopens_without_the_source(
    tmp_path, series_project, format
):
    source, project = series_project
    zipped = format == 'archive'
    destination = tmp_path / ('included.zip' if zipped else 'included')
    with series_host(
        tmp_path / 'copy', source, project, destination=destination.as_uri(), zip=zipped
    ) as app:
        app.check('save_local_series_as_copy')
        assert included_series(destination) == source.read_bytes()
        source.rename(source.with_suffix('.offline'))
        app.check('reopen_local_series_copy')


def test_replace_linked_series_from_another_folder_with_the_same_leaf_and_undo(
    tmp_path, series_project
):
    source, project = series_project
    replacement = tmp_path / 'other-run' / source.name
    replacement.parent.mkdir()
    shutil.copyfile(REPLACEMENT, replacement)
    with series_host(
        tmp_path / 'replace', source, project, replacement=replacement.as_uri()
    ) as app:
        app.check('replace_linked_series_same_name')


@pytest.fixture(scope='module')
def carried_series_actor(tmp_path_factory):
    library = tmp_path_factory.mktemp('carried-series-actor') / 'mutation.so'
    compiler = shutil.which('cc')
    assert compiler, 'The same-size HDF5 actor requires the native C compiler'
    source = SERIES.parents[1] / 'carried_series_mutation.c'
    build = subprocess.run(
        [
            compiler,
            '-shared',
            '-fPIC',
            str(source),
            '-o',
            str(library),
            *(['-ldl'] if sys.platform == 'linux' else []),
        ],
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
    )
    assert build.returncode == 0, build.stderr
    return library


def prepare_series_mutation(monkeypatch, library, mailbox, prefix):
    expected = REPLACEMENT.read_bytes()
    # The uncompressed first pattern is 500, 501, ... . Changing the second byte of
    # its first float gives 501 without changing the HDF5 layout or the file size.
    first_pattern = struct.pack('<32f', *range(500, 532))
    assert expected.count(first_pattern) == 1, 'The authored first pattern has one physical row'
    byte = expected.index(first_pattern) + 1
    changed = expected[:byte] + struct.pack('<f', 501)[1:2] + expected[byte + 1 :]
    assert changed != expected and len(changed) == len(expected)
    receipt = mailbox / 'mutation.txt'
    preload = 'LD_PRELOAD' if sys.platform == 'linux' else 'DYLD_INSERT_LIBRARIES'
    monkeypatch.setenv(preload, str(library), prepend=':')
    monkeypatch.setenv('EDI_TEST_SERIES_STAGE_PREFIX', str(prefix.resolve()))
    monkeypatch.setenv('EDI_TEST_SERIES_ARM', str(mailbox / 'armed-source.txt'))
    monkeypatch.setenv('EDI_TEST_SERIES_BYTE', str(byte))
    monkeypatch.setenv('EDI_TEST_SERIES_VALUE', str(changed[byte]))
    monkeypatch.setenv('EDI_TEST_SERIES_RECEIPT', str(receipt))
    return expected, changed, receipt


def archive_carried_source(project, archive_path):
    with zipfile.ZipFile(archive_path, 'w') as archive:
        for file in sorted(project.rglob('*')):
            if file.is_file():
                archive.write(file, file.relative_to(project))
    project.rename(project.with_name('offline-project'))


def assert_carried_series_mutated(receipt, prefix, changed):
    assert receipt.is_file(), 'The measured byte changes only after the actual stage is created'
    stage, mutated = receipt.read_text().splitlines()
    assert stage.startswith(str(prefix.resolve())), 'The actor entered the selected publication'
    assert Path(mutated).read_bytes() == changed, 'The measured HDF5 source changed at equal size'


def require_stable_report(archive_path):
    with zipfile.ZipFile(archive_path) as archive:
        assert archive.read('reports/staging.html') == b'<p>New report stable</p>'
    return archive_path.read_bytes()


@pytest.mark.skipif(sys.platform not in {'linux', 'darwin'}, reason='POSIX staging actor')
@pytest.mark.parametrize('operation', ['save-as', 'report-write-back'])
def test_same_size_carried_series_change_refuses_publication(
    tmp_path, monkeypatch, carried_series_actor, operation
):
    project = tmp_path / 'project'
    project.mkdir()
    source = project / 'scans' / REPLACEMENT.name
    mailbox = tmp_path / 'mailbox'
    archive_path = tmp_path / 'reports.zip'
    stable = tmp_path / 'stable'
    rejected = tmp_path / 'rejected'
    report = operation == 'report-write-back'
    prefix = mailbox / 'tmp/edi-archives/reports-' if report else tmp_path / 'saved-'
    expected, changed, receipt = prepare_series_mutation(
        monkeypatch, carried_series_actor, mailbox, prefix
    )

    with series_host(
        mailbox,
        source,
        project,
        operationSource=(archive_path if report else project).as_uri(),
        report=report,
        destination=stable.as_uri(),
        rejected=rejected.as_uri(),
    ) as app:
        app.check('prepare_empty_series_project')
        source.parent.mkdir(parents=True, exist_ok=True)
        source.write_bytes(expected)
        app.check('save_carried_series_source')
        if report:
            archive_carried_source(project, archive_path)

        publication = mailbox / 'carried-publication.json'
        app.check('carried_series_publication', 'stable')
        result = json.loads(publication.read_text())
        assert result['accepted'], result['reason']
        assert included_series(archive_path if report else stable) == expected
        archived_before = require_stable_report(archive_path) if report else None

        app.check('carried_series_publication', 'changed')
        assert_carried_series_mutated(receipt, prefix, changed)
        result = json.loads(publication.read_text())
        assert not result['accepted'] and result['reason'], (
            f'{operation} must report refusal after a same-size change during staging: {result}'
        )
        if report:
            assert archive_path.read_bytes() == archived_before, 'The prior archive remains intact'
        else:
            assert not rejected.exists(), 'A refused Save As leaves no published destination'


def test_saved_web_hdf5_reopens_as_a_series_from_its_warm_cache(
    tmp_path, monkeypatch, loopback_host, series_project
):
    source, project = series_project
    base, payloads, requests, _, offline = loopback_host
    url = base + SERIES_PATH
    payloads[SERIES_PATH] = source.read_bytes()
    monkeypatch.setenv('EDI_CACHE_DIR', str(tmp_path / 'cache'))
    monkeypatch.setenv('NO_PROXY', '127.0.0.1')
    monkeypatch.setenv('no_proxy', '127.0.0.1')
    with series_host(tmp_path / 'web', source, project, url=url) as app:
        app.check('load_web_series')
        assert (SERIES_PATH, None) in requests, (
            'The original load downloads the authored web series'
        )
        record = saved_experiment(project)
        assert '_data_source.url' in record and url in record, (
            'Save As retains the exact originating URL in the experiment record'
        )
        before = list(requests)
        offline.set()
        app.check('reopen_web_series')
        assert requests == before, (
            'Reopen and reading the last pattern use the verified warm cache'
        )
