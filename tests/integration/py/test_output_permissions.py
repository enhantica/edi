# SPDX-License-Identifier: BSD-3-Clause
"""What a command or an export writes of a project is no more open than the project (ADR-0137).

The expected modes are the ones the test gives the project's folder; the umask is 022.
"""

import os
import shutil
import stat
import sys
from pathlib import Path

import edi
import pytest
from edi.__main__ import main

ROOT = Path(__file__).resolve().parents[3]
EXAMPLES = ROOT / 'tests/fixtures/projects'
PROJECT = EXAMPLES / 'pd-neut-cwl_lbco-hrpt/project'
# What a program can hold: cryspy no constraints, MAUD only X-ray patterns.
EXPORTED = {
    'cryspy': 'pd-neut-cwl_cosio-d20_start-1',
    'FullProf': 'pd-neut-cwl_lbco-hrpt',
    'GSAS-II': 'pd-neut-cwl_lbco-hrpt',
    'Jana2020': 'pd-neut-cwl_lbco-hrpt',
    'MAUD': 'pd-xray-cwl_pbso4-lab',
    'TOPAS': 'pd-neut-cwl_lbco-hrpt',
}
pytestmark = pytest.mark.skipif(sys.platform == 'win32', reason='folders have no mode there')


@pytest.fixture(autouse=True)
def usual_mask():
    before = os.umask(0o022)
    yield
    os.umask(before)


def mode(path: Path) -> str:
    return oct(stat.S_IMODE(path.stat().st_mode))


@pytest.fixture
def private(tmp_path):
    """A project folder only its owner may open."""
    folder = shutil.copytree(PROJECT, tmp_path / 'project')
    folder.chmod(0o700)
    return folder


@pytest.mark.parametrize('command', ['fit', 'calc'])
def test_an_output_folder_is_as_private_as_the_project(tmp_path, private, command):
    assert main([command, str(private), '--output', str(tmp_path / 'out')]) == 0, (
        'the command ends well'
    )
    assert mode(tmp_path / 'out') == oct(0o700), 'nobody else may open a private project'


@pytest.mark.parametrize('own', [0o750, 0o755], ids=['group', 'open'])
def test_an_output_folder_is_as_open_as_the_project(tmp_path, private, own):
    private.chmod(own)
    assert main(['calc', str(private), '--output', str(tmp_path / 'out')]) == 0, (
        'the command ends well'
    )
    assert mode(tmp_path / 'out') == oct(own), 'those who may open the project may open its output'


def exportable(folder: Path) -> edi.Project:
    """The project with the background heights held, as GSAS-II and Jana2020 cannot fit them."""
    project = edi.Project.load(folder)
    for experiment in project.experiments:
        for point in experiment.background:
            point.intensity.free = False
    return project


@pytest.mark.parametrize('program', EXPORTED)
def test_an_export_of_a_private_project_is_private(tmp_path, program):
    source = shutil.copytree(EXAMPLES / EXPORTED[program] / 'project', tmp_path / 'project')
    source.chmod(0o700)
    # MAUD cannot fit this pattern's asymmetry either, so there every value is held.
    exportable(source).export(program, tmp_path / 'out', fixed=program == 'MAUD')
    assert mode(tmp_path / 'out') == oct(0o700), 'nobody else may open a private project'


@pytest.mark.skipif(sys.platform != 'linux', reason='set-group-ID on a folder is Linux')
@pytest.mark.parametrize('own', [0o700, 0o750], ids=['private', 'group'])
def test_an_export_keeps_the_group_of_a_shared_folder(tmp_path, private, own):
    private.chmod(own)
    shared = tmp_path / 'shared'
    shared.mkdir()
    shared.chmod(0o2775)
    exportable(private).export('FullProf', shared / 'out')
    assert mode(shared / 'out') == oct(own | stat.S_ISGID), (
        'the export is as open as the project and passes the group of the shared folder on'
    )
    assert (shared / 'out').stat().st_gid == shared.stat().st_gid, (
        'the export belongs to the group of the shared folder'
    )


def test_copies_of_an_archive_have_the_usual_permissions(tmp_path):
    archive = Path(shutil.make_archive(str(tmp_path / 'one'), 'zip', PROJECT))
    assert main(['calc', str(archive), '--output', str(tmp_path / 'out')]) == 0, (
        'the command ends well'
    )
    edi.Project.load(archive).export('FullProf', tmp_path / 'fullprof')
    assert mode(tmp_path / 'out') == oct(0o755), (
        'a project without a folder of its own gives an output as any program does'
    )
    assert mode(tmp_path / 'fullprof') == oct(0o755), (
        'a project without a folder of its own gives an export as any program does'
    )
