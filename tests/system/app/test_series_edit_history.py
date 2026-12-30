"""History carries a series through moves without storing measured columns."""

import hashlib
import re
import shutil
import zipfile
from pathlib import Path

import pytest

from tests.integration.app import test_nexus_series_lifecycle as nexus
from tests.integration.app.test_nexus_series_lifecycle import (
    REPLACEMENT,
    ROOT,
    SERIES,
    saved_experiment,
    series_host,
)

series_project = nexus.series_project


@pytest.fixture
def joint_series(tmp_path):
    fixture = (
        ROOT / 'tests/fixtures/projects/pd-neut-cwl_cosio-d20_scan-3f/project/experiments/d20_scan'
    )
    source = sorted(fixture.glob('*.dat'))
    assert len(source) == 3, 'The committed D20 series contains three independent measured files'
    project = tmp_path / 'project'
    shutil.copytree(
        ROOT / 'tests/fixtures/projects/pd-neut-cwl_cosio-d20_start-4/project', project
    )
    original = tmp_path / 'original'
    original.mkdir()
    files = [
        Path(shutil.copyfile(member, original / f'{group}-{point}.dat'))
        for group in ('beam', 'sample')
        for point, member in enumerate(source, start=1)
    ]
    return project, original, files, len(source)


def test_replacing_same_named_measured_series_is_one_way(tmp_path, series_project):
    source, project = series_project
    replacement = tmp_path / 'other-run' / source.name
    replacement.parent.mkdir()
    shutil.copyfile(REPLACEMENT, replacement)
    with series_host(
        tmp_path / 'replace', source, project, replacement=replacement.as_uri()
    ) as app:
        app.check('replace_linked_series_same_name')


def test_redo_first_series_requires_the_original_source_bytes(tmp_path, series_project):
    source, project = series_project
    original = source.read_bytes()
    with series_host(tmp_path / 'replay', source, project) as app:
        app.check('undo_series_for_replay')
        source.unlink()
        app.check('refuse_series_replay')
        source.write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
        app.check('refuse_series_replay')
        source.write_bytes(original)
        app.check('replay_series')


def test_moved_linked_series_keeps_the_link_after_template_undo(tmp_path, series_project):
    source, project = series_project
    destination = tmp_path / 'other' / 'nested' / 'moved'
    destination.parent.mkdir(parents=True)
    with series_host(tmp_path / 'move', source, project, destination=destination.as_uri()) as app:
        app.check('move_linked_series')
    record = saved_experiment(destination)
    line = re.search(r'^_data_source\.path\s+["\']?([^"\'\n]+)', record, re.MULTILINE)
    assert line, 'The saved template must retain a data-source path after the move and Undo'
    linked = (destination / line[1].strip()).resolve()
    assert linked == source.resolve(), 'The post-Undo link resolves from the new project directory'
    assert (
        hashlib.sha256(linked.read_bytes()).digest()
        == hashlib.sha256(SERIES.read_bytes()).digest()
    ), 'The new relative path references the original measured bytes'


@pytest.mark.parametrize('format', ['folder', 'archive'])
def test_save_as_copies_every_joint_series_member(tmp_path, joint_series, format):
    project, original, files, points = joint_series
    zipped = format == 'archive'
    destination = tmp_path / ('included.zip' if zipped else 'included')
    expected = {p.name: hashlib.sha256(p.read_bytes()).digest() for p in files}
    with series_host(
        tmp_path / 'joint',
        files[0],
        project,
        destination=destination.as_uri(),
        zip=zipped,
        members=[p.as_uri() for p in files],
        points=points,
    ) as app:
        app.check('copy_folder_series')
        if zipped:
            with zipfile.ZipFile(destination) as archive:
                copied = {
                    Path(entry).name: hashlib.sha256(archive.read(entry)).digest()
                    for entry in archive.namelist()
                    if entry.endswith('.dat')
                }
        else:
            copied = {
                entry.name: hashlib.sha256(entry.read_bytes()).digest()
                for entry in destination.rglob('*.dat')
            }
        assert copied == expected, (
            'The save must include every original series member byte for byte'
        )
        original.rename(tmp_path / 'offline')
        app.check('reopen_folder_series_copy')


def test_save_as_missing_joint_series_member_leaves_no_partial_copy(tmp_path, joint_series):
    project, original, files, points = joint_series
    destination = tmp_path / 'included'
    with series_host(
        tmp_path / 'missing',
        files[0],
        project,
        destination=destination.as_uri(),
        zip=False,
        members=[p.as_uri() for p in files],
        points=points,
        sourceFolder=original.as_uri(),
        missing=files[-1].name,
    ) as app:
        app.check('copy_folder_series')
    assert not destination.exists(), 'A refused copying Save As publishes no partial project'
