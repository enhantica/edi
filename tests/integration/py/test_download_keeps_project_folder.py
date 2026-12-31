# SPDX-License-Identifier: BSD-3-Clause
"""A project without a digest in the index is unpacked into a folder named by its id alone."""

import json
import zipfile

import edi
import pytest


@pytest.fixture
def source(tmp_path):
    """A collection of one project archive, whose index records no size and digest."""
    folder = tmp_path / 'collection'
    folder.mkdir()
    with zipfile.ZipFile(folder / 'thesis.zip', 'w') as archive:
        archive.writestr('case/project.edi', 'first\n')
    files = [{'path': 'thesis.zip', 'format': 'zip'}]
    index = {
        'schema': 'edi-data-index/1',
        'entries': [{'id': 'thesis', 'kind': 'project', 'files': files}],
    }
    (folder / 'index.json').write_text(json.dumps(index), encoding='utf-8')
    return folder


def test_second_download_keeps_what_was_added_to_the_project(source, tmp_path):
    first = edi.download_data('thesis', tmp_path / 'data', source=source)
    project = tmp_path / 'data' / 'thesis' / 'case'
    assert str(project) == first, 'the project is unpacked into a folder named by its id'
    (project / 'notes.txt').write_text('my fit', encoding='utf-8')
    assert edi.download_data('thesis', tmp_path / 'data', source=source) == first, (
        'a second download answers the folder already there'
    )
    assert (project / 'notes.txt').read_text(encoding='utf-8') == 'my fit', (
        'a second download keeps what the user added'
    )


def test_folder_of_the_user_with_the_same_name_is_refused_and_kept(source, tmp_path):
    own = tmp_path / 'data' / 'thesis'
    own.mkdir(parents=True)
    (own / 'table.txt').write_text('my results', encoding='utf-8')
    with pytest.raises(ValueError, match='thesis exists and is not a complete download'):
        edi.download_data('thesis', tmp_path / 'data', source=source)
    assert [path.name for path in own.iterdir()] == ['table.txt'], 'nothing is added to the folder'
    assert (own / 'table.txt').read_text(encoding='utf-8') == 'my results', (
        "the user's own file is unchanged"
    )


def test_overwrite_still_replaces_the_folder(source, tmp_path):
    first = edi.download_data('thesis', tmp_path / 'data', source=source)
    project = tmp_path / 'data' / 'thesis' / 'case'
    (project / 'project.edi').write_text('edited\n', encoding='utf-8')
    (project / 'notes.txt').write_text('my fit', encoding='utf-8')
    assert (
        edi.download_data('thesis', tmp_path / 'data', source=source, overwrite=True) == first
    ), 'overwrite unpacks into the same folder'
    assert (project / 'project.edi').read_text(encoding='utf-8') == 'first\n', (
        "overwrite brings back the collection's file"
    )
    assert not (project / 'notes.txt').exists(), 'overwrite replaces the whole folder'
