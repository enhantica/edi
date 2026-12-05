"""Inspect a native NeXus save with the independent HDF5 reader."""

import base64
import json
import subprocess

from tests.fixtures.online_links.project import scan_project, write_members
from tests.integration.app.online_load_host import run_online_host


def h5dump(archive, *options):
    result = subprocess.run(
        ['h5dump', *options, str(archive)], capture_output=True, timeout=6, check=False
    )
    assert result.returncode == 0, (
        'An independent HDF5 reader opens the archive: ' + result.stderr.decode()
    )
    return result.stdout


def test_native_hdf5_save_has_lossless_project_and_plottable_data(tmp_path):
    project = tmp_path / 'project'
    files = scan_project(project)
    write_members(project, files)
    archive = tmp_path / 'shared.h5'
    mailbox = tmp_path / 'host'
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

    layout = h5dump(archive, '-A')
    for value in (b'NXentry', b'NXcollection', b'NXdata', b'NXsample', b'NXinstrument'):
        assert value in layout, (
            'The independently opened archive exposes the standard NeXus groups'
        )
    for value in (b'intensity_meas', b'intensity_calc', b'two_theta', b'deg', b'signal', b'axes'):
        assert value in layout, 'The independently opened NeXus layer describes intensity and axes'
