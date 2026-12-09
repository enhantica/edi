"""Inspect a native NeXus save with the independent HDF5 reader."""

import base64
import json

import pytest

from tests.fixtures.online_links.hdf5 import h5dump
from tests.fixtures.online_links.project import scan_project, write_members
from tests.integration.app.online_load_host import run_online_host


@pytest.fixture(scope='module')
def native_archive(tmp_path_factory):
    directory = tmp_path_factory.mktemp('native-archive')
    project = directory / 'project'
    files = scan_project(project)
    write_members(project, files)
    archive = directory / 'shared.h5'
    mailbox = directory / 'host'
    with run_online_host(
        mailbox,
        session_type='OnlineLinkArchiveSession',
        failure_entries=False,
        offline_http=True,
    ) as host:
        (mailbox / 'archive.json').write_text(
            json.dumps({'project': project.as_uri(), 'archive': archive.as_uri()})
        )
        host.check('save_hdf5')
        folder_record = base64.b64decode((mailbox / 'folder-project.b64').read_bytes())
    return archive, folder_record


def test_native_hdf5_save_has_lossless_project(native_archive, tmp_path):
    archive, folder_record = native_archive
    extracted = tmp_path / 'project.edi'
    h5dump(archive, '-d', '/entry/edi_project/project.edi', '-b', 'LE', '-o', str(extracted))
    assert extracted.read_bytes() == folder_record, (
        'Round-trip self-consistency: the archive dataset matches the saved project bytes'
    )
    storage = h5dump(archive, '-pH', '-d', '/entry/edi_project/project.edi')
    assert b'H5T_STD_U8' in storage and b'CHUNKED' in storage, (
        'The native project record is a chunked unsigned byte dataset'
    )
    assert b'COMPRESSION DEFLATE' in storage and b'LEVEL 4' in storage, (
        'Native project records use the declared compression level'
    )


def test_native_hdf5_save_has_plottable_data(native_archive):
    archive, _ = native_archive
    layout = h5dump(archive, '-A')
    for value in (b'NXentry', b'NXcollection', b'NXdata', b'NXsample', b'NXinstrument'):
        assert value in layout, (
            'The independently opened archive exposes the standard NeXus groups'
        )
    for value in (b'intensity_meas', b'intensity_calc', b'two_theta', b'deg', b'signal', b'axes'):
        assert value in layout, 'The independently opened NeXus layer describes intensity and axes'
