# SPDX-License-Identifier: BSD-3-Clause
"""The folder a project saved as an archive works in is closed to other users (ADR-0137)."""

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


@pytest.fixture
def project(tmp_path):
    """A project opened from a folder only its owner may open."""
    folder = shutil.copytree(PROJECT, tmp_path / 'project')
    folder.chmod(0o700)
    return edi.Project.load(folder)


def closed_to_others(project: edi.Project) -> bool:
    """Whether one of edi's own folders on the way to the project's files is the user's alone."""
    folder = Path(project.metadata.path)
    ways = [folder, *folder.parents]
    # Everything edi unpacks or stages lies in this folder of the system's temporary one.
    own = ways[: [way.name for way in ways].index('edi-archives')]
    return any(stat.S_IMODE(way.stat().st_mode) == 0o700 for way in own)


@pytest.mark.parametrize('name', ['one.zip', 'one.h5'])
def test_the_working_folder_is_closed_after_save_as(tmp_path, project, name):
    project.save_as(tmp_path / name)
    assert (Path(project.metadata.path) / 'project.edi').is_file(), (
        'the project works from an unpacked copy of its archive'
    )
    assert closed_to_others(project), 'nobody else reaches the files of a private project'


def test_the_working_folder_is_closed_after_a_later_save(tmp_path, project):
    project.save_as(tmp_path / 'one.zip')
    before = Path(project.metadata.path)
    project.save()
    after = Path(project.metadata.path)
    assert closed_to_others(project), 'nobody else reaches the files of a private project'
    assert after != before, 'a save to the archive works from a new copy'
    assert not before.parent.exists(), 'the earlier copy goes with the private folder around it'
    assert edi.Project.load(tmp_path / 'one.zip').name == project.name, 'the archive opens again'
