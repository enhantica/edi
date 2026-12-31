# SPDX-License-Identifier: BSD-3-Clause
"""save_as and export_zip write only to a new name, as Save project as does (ADR-0137)."""

import threading
from pathlib import Path

import edi
import numpy as np
import pytest

ROOT = Path(__file__).resolve().parents[1]
FIRST = ROOT / 'tests/fixtures/projects/pd-neut-cwl_y2o3-spodi/project'
SECOND = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'


def tree(folder: Path) -> list:
    return sorted(
        (
            str(item.relative_to(folder)),
            item.is_symlink(),
            item.read_bytes() if item.is_file() else b'',
        )
        for item in folder.rglob('*')
    )


def measured(project) -> np.ndarray:
    return np.asarray(project.experiment.data.intensity_meas)


@pytest.fixture
def other(tmp_path):
    """A second, different project B, with a file only B holds."""
    project = edi.Project.load(str(SECOND))
    project.metadata.title = 'Project B'
    place = tmp_path / 'B'
    project.save_as(place)
    (place / 'notes-only-in-B.txt').write_text('the only copy')
    return place


@pytest.mark.parametrize('suffix', ['', '.zip', '.h5'])
def test_another_project_is_refused_and_kept(tmp_path, other, suffix):
    project = edi.Project.load(str(FIRST))
    project.metadata.title = 'Project A'
    target = other
    if suffix:
        target = tmp_path / f'B{suffix}'
        edi.Project.load(str(other)).save_as(target)
    before = tree(tmp_path)
    with pytest.raises(edi.IoError, match=r'already exists: use save\(\) for the open project'):
        project.save_as(target)
    assert tree(tmp_path) == before
    assert project.metadata.title == 'Project A'


@pytest.mark.parametrize('kind', ['empty', 'file', 'link', 'own', 'stopped-save'])
def test_every_taken_name_is_refused(tmp_path, kind):
    project = edi.Project.load(str(FIRST))
    target = tmp_path / 'target'
    if kind == 'empty':
        target.mkdir()
    elif kind == 'file':
        target.write_text('kept')
    elif kind == 'link':
        (tmp_path / 'linked').mkdir()
        target.symlink_to(tmp_path / 'linked')
    elif kind == 'own':
        project.save_as(target)
    else:
        holder = tmp_path / '.target.crysta-save-1'
        (holder / 'previous').mkdir(parents=True)
        (holder / 'previous' / 'project.edi').write_text('the earlier project')
        (holder / 'journal').write_text('crysta-folder-swap\nswapping\ntarget\n')
    before = tree(tmp_path)
    with pytest.raises(edi.IoError, match='choose a new name'):
        project.save_as(target)
    with pytest.raises(edi.IoError, match='choose a new name'):
        project.export_zip(target)
    assert tree(tmp_path) == before


def test_two_saves_to_one_new_name_keep_the_first_whole(tmp_path):
    target = tmp_path / 'shared'
    first, second = edi.Project.load(str(FIRST)), edi.Project.load(str(SECOND))
    first.metadata.title, second.metadata.title = 'First', 'Second'
    outcomes = {}
    start = threading.Barrier(2)

    def save(name, project):
        start.wait()
        try:
            project.save_as(target)
            outcomes[name] = 'saved'
        except edi.IoError as error:
            outcomes[name] = str(error)

    threads = [
        threading.Thread(target=save, args=item) for item in (('First', first), ('Second', second))
    ]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    winners = [name for name, outcome in outcomes.items() if outcome == 'saved']
    assert len(winners) == 1, outcomes
    loser = 'Second' if winners == ['First'] else 'First'
    assert 'already exists' in outcomes[loser]
    reopened = edi.Project.load(str(target))
    assert reopened.metadata.title == winners[0]
    expected = measured(edi.Project.load(str(FIRST if winners == ['First'] else SECOND)))
    assert np.array_equal(measured(reopened), expected)
    assert [path.name for path in tmp_path.iterdir()] == ['shared']


def test_a_new_name_and_an_ordinary_save_read_back_exactly(tmp_path):
    project = edi.Project.load(str(FIRST))
    expected = measured(project)
    project.metadata.title = 'Saved as'
    project.save_as(tmp_path / 'new')
    reopened = edi.Project.load(str(tmp_path / 'new'))
    assert reopened.metadata.title == 'Saved as'
    assert np.array_equal(measured(reopened), expected)
    project.metadata.title = 'Saved again'
    project.save()
    reopened = edi.Project.load(str(tmp_path / 'new'))
    assert reopened.metadata.title == 'Saved again'
    assert np.array_equal(measured(reopened), expected)
    project.export_zip(tmp_path / 'copy.zip')
    assert edi.Project.load(str(tmp_path / 'copy.zip')).metadata.title == 'Saved again'
