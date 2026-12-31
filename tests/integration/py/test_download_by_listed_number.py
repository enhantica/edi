# SPDX-License-Identifier: BSD-3-Clause
"""The number printed beside an entry downloads that entry, also from a listing of one kind."""

import json
from pathlib import Path

import edi
import pytest

# In the order of a listing, by id: structure, experiment, data, structure, data.
KINDS = {'a': 'structure', 'b': 'experiment', 'c': 'data', 'd': 'structure', 'e': 'data'}


def collection(folder, kinds):
    folder.mkdir()
    entries = []
    for entry_id, kind in kinds.items():
        (folder / f'file-{entry_id}.txt').write_text(entry_id, encoding='utf-8')
        files = [{'path': f'file-{entry_id}.txt', 'format': 'txt'}]
        entries.append({'id': entry_id, 'kind': kind, 'files': files})
    (folder / 'index.json').write_text(
        json.dumps({'schema': 'edi-data-index/1', 'entries': entries}), encoding='utf-8'
    )
    return folder


def printed(capsys, kind, source):
    capsys.readouterr()
    edi.list_data(kind, source=source)
    return [tuple(line.split()[:2]) for line in capsys.readouterr().out.splitlines()[1:]]


@pytest.mark.parametrize(
    ('kind', 'rows'),
    [
        ('', [('1', 'a'), ('2', 'b'), ('3', 'c'), ('4', 'd'), ('5', 'e')]),
        ('experiment', [('2', 'b')]),
        ('data', [('3', 'c'), ('5', 'e')]),
        ('project', []),
    ],
)
def test_listed_number_downloads_the_entry_of_its_row(tmp_path, capsys, kind, rows):
    source = collection(tmp_path / 'collection', KINDS)
    listed = printed(capsys, kind, source)
    assert listed == rows, 'an entry is listed with its place in the whole listing'
    for number, entry_id in listed:
        path = edi.download_data(number, tmp_path / 'data', source=source)
        assert Path(path).read_text(encoding='utf-8') == entry_id, (
            'the number printed beside an entry downloads that entry'
        )


def test_id_of_digits_names_its_entry_before_a_row(tmp_path):
    source = collection(tmp_path / 'collection', {'1000041': 'data', '2': 'data', 'a': 'data'})
    # By id the rows are 1000041, 2, a.
    for name, entry_id in (('1000041', '1000041'), ('2', '2'), (2, '2'), (3, 'a'), (1, '1000041')):
        path = edi.download_data(name, tmp_path / 'data', source=source)
        assert Path(path).read_text(encoding='utf-8') == entry_id, (
            'an id wins over a row number, and other numbers are rows'
        )
