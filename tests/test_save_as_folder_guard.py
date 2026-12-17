# SPDX-License-Identifier: BSD-3-Clause
"""save_as(folder) writes over its own earlier project but never over other files (ADR-0137)."""

from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'docs/user/cli/pd-neut-cwl_y2o3-spodi/project'


def tree(folder: Path) -> list:
    return sorted(
        (
            str(item.relative_to(folder)),
            item.is_symlink(),
            item.read_bytes() if item.is_file() else b'',
        )
        for item in folder.rglob('*')
    )


def taken(kind: str, place: Path) -> Path:
    if kind == 'other-files':
        place.mkdir()
        (place / 'thesis.txt').write_text('my thesis')
        (place / 'data.xye').write_text('1 2 3')
    elif kind == 'file':
        place.write_text('kept')
    elif kind == 'link':
        (place.parent / 'linked').mkdir()
        place.symlink_to(place.parent / 'linked')
    elif kind == 'stopped-save':
        holder = place.parent / f'.{place.name}.crysta-save-1'
        (holder / 'previous').mkdir(parents=True)
        (holder / 'previous' / 'project.edi').write_text('the earlier project')
        (holder / 'journal').write_text(f'crysta-folder-swap\nswapping\n{place.name}\n')
    return place


@pytest.mark.parametrize('kind', ['other-files', 'file', 'link', 'stopped-save'])
def test_a_folder_of_other_files_is_refused_and_kept(tmp_path, kind):
    target = taken(kind, tmp_path / 'target')
    before = tree(tmp_path)
    project = edi.Project.load(str(SOURCE))
    with pytest.raises(edi.IoError, match='choose a new name'):
        project.save_as(target)
    assert tree(tmp_path) == before


def test_an_empty_folder_a_new_name_and_its_own_project_are_written(tmp_path):
    project = edi.Project.load(str(SOURCE))
    (tmp_path / 'empty').mkdir()
    project.save_as(tmp_path / 'empty')
    assert (tmp_path / 'empty' / 'project.edi').is_file()
    project.save_as(tmp_path / 'new')
    edi.Project.load(str(SOURCE)).save_as(tmp_path / 'new')
    project.save()
    assert edi.Project.load(str(tmp_path / 'new')).location
