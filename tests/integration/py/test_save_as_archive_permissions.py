# SPDX-License-Identifier: BSD-3-Clause
"""A project saved as one .zip or .h5 file is no more open than the project itself (ADR-0137).

The expected modes are the ones the test gives the project's folder or archive, without the right
to run it and cut by the umask it sets.
"""

import os
import shutil
import stat
import sys
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
PROJECT = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco_simulation/project'
pytestmark = pytest.mark.skipif(sys.platform == 'win32', reason='files have no mode there')


@pytest.fixture(autouse=True)
def usual_mask():
    before = os.umask(0o022)
    yield
    os.umask(before)


def mode(path: Path) -> str:
    return oct(stat.S_IMODE(path.stat().st_mode))


@pytest.fixture
def private(tmp_path):
    """A project opened from a folder only its owner may open."""
    folder = shutil.copytree(PROJECT, tmp_path / 'project')
    folder.chmod(0o700)
    return edi.Project.load(folder)


@pytest.mark.parametrize('name', ['one.zip', 'one.h5'])
def test_an_archive_of_a_private_project_is_private(tmp_path, private, name):
    private.save_as(tmp_path / name)
    assert mode(tmp_path / name) == oct(0o600), 'nobody else may read a private project'


@pytest.mark.parametrize(
    ('own', 'mask', 'archive'),
    [(0o750, 0o022, 0o640), (0o755, 0o022, 0o644), (0o775, 0o077, 0o600)],
    ids=['group', 'open', 'umask-077'],
)
def test_an_archive_is_as_open_as_the_project_and_the_umask_allow(
    tmp_path, private, own, mask, archive
):
    (tmp_path / 'project').chmod(own)
    os.umask(mask)
    private.export_zip(tmp_path / 'one.zip')
    assert mode(tmp_path / 'one.zip') == oct(archive), (
        'those who may read the project may read its archive, unless the umask says otherwise'
    )


@pytest.mark.parametrize('own', [0o600, 0o640, 0o664], ids=['private', 'group', 'group-write'])
def test_an_archive_written_again_keeps_its_permissions(tmp_path, own):
    archive = Path(shutil.make_archive(str(tmp_path / 'one'), 'zip', PROJECT))
    archive.chmod(own)
    edi.Project.load(archive).save()
    assert mode(archive) == oct(own), 'a save leaves the permissions the user gave the archive'


def test_a_copy_of_a_private_archive_is_private(tmp_path):
    archive = Path(shutil.make_archive(str(tmp_path / 'one'), 'zip', PROJECT))
    archive.chmod(0o600)
    edi.Project.load(archive).save_as(tmp_path / 'second.zip')
    assert mode(tmp_path / 'second.zip') == oct(0o600), (
        'the copy is as private as the archive it was opened from'
    )


def test_a_project_without_a_folder_gives_a_usual_archive(tmp_path):
    edi.Project(name='small').save_as(tmp_path / 'one.zip')
    assert mode(tmp_path / 'one.zip') == oct(0o644), (
        'a first save makes a file as any program does'
    )


@pytest.mark.skipif(sys.platform != 'linux', reason='set-group-ID on a folder is Linux')
def test_a_shared_folder_hands_its_group_on(tmp_path, private):
    shared = tmp_path / 'shared'
    shared.mkdir()
    shared.chmod(0o2770)
    private.save_as(shared / 'one.zip')
    assert mode(shared / 'one.zip') == oct(0o600), 'a private project stays private there'
    assert (shared / 'one.zip').stat().st_gid == shared.stat().st_gid, (
        'the archive belongs to the group of the shared folder'
    )
