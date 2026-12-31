# SPDX-License-Identifier: BSD-3-Clause
"""Data outside a project stays linked however often the project is saved (ADR-0069)."""

import shutil
import zipfile
from pathlib import Path

import edi
import pytest

PROJECT = Path(__file__).resolve().parents[3] / 'docs/user/cli/pd-neut-cwl_lbco-hrpt_nexus/project'


@pytest.fixture
def project(tmp_path):
    """The shipped NeXus example with its data file beside the project folder."""
    shutil.copytree(PROJECT, tmp_path / 'project')
    (tmp_path / 'outside').mkdir()
    shutil.move(tmp_path / 'project/data/hrpt.nxs', tmp_path / 'outside/hrpt.nxs')
    experiment = tmp_path / 'project/experiments/hrpt.edi'
    text = experiment.read_text(encoding='utf-8')
    assert 'path data/hrpt.nxs' in ' '.join(text.split()), (
        'The shipped example names its data file as expected'
    )
    experiment.write_text(text.replace('data/hrpt.nxs', '../outside/hrpt.nxs'), encoding='utf-8')
    return edi.Project.load(tmp_path / 'project')


def link(text):
    """The path an experiment's file gives for its data."""
    return next(
        line.split()[1].strip('\'"')
        for line in text.splitlines()
        if line.startswith('_data_source.path')
    )


@pytest.mark.parametrize('saves', [1, 2])
def test_an_archive_keeps_its_link_when_saved_again(project, tmp_path, saves):
    archive = tmp_path / 'one.zip'
    project.save_as(archive)
    for _ in range(saves):
        project.save()
    with zipfile.ZipFile(archive) as held:
        text = held.read('experiments/hrpt.edi').decode()
    # An archive counts as a folder at its own path, so the data are one folder up.
    assert link(text) == '../outside/hrpt.nxs', (
        'The archive still leads to the data after every save'
    )


def test_an_opened_archive_keeps_its_link_through_two_saves(project, tmp_path):
    archive = tmp_path / 'one.zip'
    project.save_as(archive)
    opened = edi.Project.load(archive)
    opened.save()
    opened.save()
    with zipfile.ZipFile(archive) as held:
        text = held.read('experiments/hrpt.edi').decode()
    assert link(text) == '../outside/hrpt.nxs', (
        'An opened archive leads to the data after two saves'
    )


def test_a_folder_deeper_down_keeps_its_link_when_saved_again(project, tmp_path):
    place = tmp_path / 'a/b/copy'
    place.parent.mkdir(parents=True)
    project.save_as(place)
    project.save()
    written = link((place / 'experiments/hrpt.edi').read_text(encoding='utf-8'))
    assert written == '../../../outside/hrpt.nxs', 'The path is counted from the new folder'
    assert (place / written).samefile(tmp_path / 'outside/hrpt.nxs'), (
        'The path leads to the data file'
    )
