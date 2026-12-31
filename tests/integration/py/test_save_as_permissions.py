# SPDX-License-Identifier: BSD-3-Clause
"""save_as to a new folder gives it the permissions of the project it copies (ADR-0137).

The expected modes are the ones the test gives the project's folder, cut by the umask it sets.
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
pytestmark = pytest.mark.skipif(sys.platform == 'win32', reason='folders have no mode there')


@pytest.fixture(autouse=True)
def usual_mask():
    before = os.umask(0o022)
    yield
    os.umask(before)


def mode(path: Path) -> str:
    return oct(stat.S_IMODE(path.stat().st_mode))


@pytest.fixture
def opened(tmp_path):
    """Opens a copy of the example from a folder with the given permissions."""
    folder = shutil.copytree(PROJECT, tmp_path / 'project')

    def open_with(permissions: int):
        folder.chmod(permissions)
        return edi.Project.load(folder)

    yield open_with
    folder.chmod(0o755)


@pytest.mark.parametrize(
    ('own', 'copy'),
    [(0o700, 0o700), (0o750, 0o750), (0o755, 0o755), (0o555, 0o755)],
    ids=['private', 'group', 'open', 'read-only'],
)
def test_a_copy_has_the_permissions_of_its_project(tmp_path, opened, own, copy):
    project = opened(own)
    project.save_as(tmp_path / 'copy')
    assert mode(tmp_path / 'copy') == oct(copy), (
        "the copy is as open as the project's folder, and its owner may write in it"
    )
    assert mode(tmp_path / 'project') == oct(own), "the project's own folder keeps its mode"


@pytest.mark.parametrize(
    ('mask', 'own', 'copy'),
    [
        (0o077, 0o755, 0o700),
        (0o077, 0o775, 0o700),
        (0o027, 0o770, 0o750),
        (0o022, 0o777, 0o755),
    ],
    ids=['077-755', '077-775', '027-770', '022-777'],
)
def test_a_copy_is_no_more_open_than_the_umask_allows(tmp_path, opened, mask, own, copy):
    project = opened(own)
    os.umask(mask)
    project.save_as(tmp_path / 'copy')
    assert mode(tmp_path / 'copy') == oct(copy), 'the umask closes the copy of an open project'
    assert mode(tmp_path / 'project') == oct(own), "the project's own folder keeps its mode"


@pytest.mark.parametrize(
    ('mask', 'usual'), [(0o022, 0o755), (0o077, 0o700)], ids=['umask-022', 'umask-077']
)
def test_a_project_without_a_folder_gets_the_usual_permissions(tmp_path, mask, usual):
    os.umask(mask)
    edi.Project(name='small').save_as(tmp_path / 'new')
    assert mode(tmp_path / 'new') == oct(usual), 'a first save makes a folder as any program does'


def test_a_project_opened_from_an_archive_gets_the_usual_permissions(tmp_path):
    archive = Path(shutil.make_archive(str(tmp_path / 'one'), 'zip', PROJECT))
    edi.Project.load(archive).save_as(tmp_path / 'new')
    assert mode(tmp_path / 'new') == oct(0o755), (
        "the private folder edi unpacks an archive into says nothing of the user's wish"
    )


@pytest.mark.skipif(sys.platform != 'linux', reason='set-group-ID on a folder is Linux')
def test_a_shared_folder_hands_its_group_on(tmp_path, opened):
    project = opened(0o750)
    shared = tmp_path / 'shared'
    shared.mkdir()
    shared.chmod(0o2770)
    project.save_as(shared / 'copy')
    assert mode(shared / 'copy') == oct(0o2750), (
        'the copy is as open as the project and passes the group of the shared folder on'
    )
    assert (shared / 'copy').stat().st_gid == shared.stat().st_gid, (
        'the copy belongs to the group of the shared folder'
    )
