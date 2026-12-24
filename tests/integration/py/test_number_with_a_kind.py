# SPDX-License-Identifier: BSD-3-Clause
"""An entry has one number, the printed one, also where a kind is given with it."""

import json
from pathlib import Path

import edi
import pytest

# In the order of a listing, by id. The data are rows 2, 3 and 5, the tutorials rows 4 and 6.
KINDS = {'a': 'structure', 'b': 'data', 'c': 'data', 'd': 'tutorial', 'e': 'data', 'f': 'tutorial'}


@pytest.fixture
def source(tmp_path):
    folder = tmp_path / 'collection'
    folder.mkdir()
    entries = []
    for entry_id, kind in KINDS.items():
        (folder / f'file-{entry_id}.py').write_text(entry_id, encoding='utf-8')
        files = [{'path': f'file-{entry_id}.py', 'format': 'py'}]
        entries.append({'id': entry_id, 'kind': kind, 'name': 'Title', 'files': files})
    (folder / 'index.json').write_text(
        json.dumps({'schema': 'edi-data-index/1', 'entries': entries}), encoding='utf-8'
    )
    return folder


def printed(capsys):
    return [tuple(line.split()[:2]) for line in capsys.readouterr().out.splitlines()[1:]]


def test_printed_number_and_its_kind_give_the_entry_of_the_row(source, tmp_path, capsys):
    edi.list_data('data', source=source)
    rows = printed(capsys)
    assert rows == [('2', 'b'), ('3', 'c'), ('5', 'e')], 'data keep their places among all entries'
    collection = edi.load_collection(source)
    for number, entry_id in rows:
        assert collection.resolve(number, 'data')['id'] == entry_id, (
            'a printed number names its entry with the kind given too'
        )
        path = collection.download(int(number), tmp_path / 'data', kind='data')
        assert Path(path).read_text(encoding='utf-8') == entry_id, (
            'a printed number downloads its entry with the kind given too'
        )


def test_number_of_another_kind_is_refused(source, tmp_path):
    collection = edi.load_collection(source)
    with pytest.raises(ValueError, match="is 'a' of kind structure, not data"):
        collection.download(1, tmp_path / 'data', kind='data')
    with pytest.raises(ValueError, match='rows 1 to 6'):
        collection.resolve(7, 'data')
    with pytest.raises(ValueError, match="No entry 'a' of kind data"):
        collection.resolve('a', 'data')
    assert not (tmp_path / 'data').exists(), 'a refused number writes nothing'


def test_printed_number_of_a_tutorial_downloads_it(source, tmp_path, capsys):
    edi.list_tutorials(source=source)
    rows = printed(capsys)
    assert rows == [('4', 'd'), ('6', 'f')], 'tutorials keep their places among all entries'
    for number, entry_id in rows:
        path = edi.download_tutorial(number, tmp_path / 't', file_format='py', source=source)
        assert Path(path).read_text(encoding='utf-8') == entry_id, (
            'the number printed beside a tutorial downloads that tutorial'
        )
