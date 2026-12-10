"""Exercise load, Undo and saved links with a small independently generated NeXus series."""

import json
import shutil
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
    project = tmp_path / 'project'
    project.mkdir()
    return source, project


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
        if zipped:
            with zipfile.ZipFile(destination) as archive:
                [member] = [name for name in archive.namelist() if name.endswith('.h5')]
                assert archive.read(member) == source.read_bytes()
        else:
            [member] = destination.rglob('*.h5')
            assert member.read_bytes() == source.read_bytes()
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
