# SPDX-License-Identifier: BSD-3-Clause
"""What the reader of a collection index keeps of an entry and why it refuses one."""

import json

import edi
import pytest

DIGEST = '0' * 64


def index_text(*entries):
    return json.dumps({'schema': 'edi-data-index/1', 'entries': list(entries)})


def entry(entry_id='witness', **members):
    files = [{'path': f'{entry_id}/scan.xye', 'format': 'xye'}]
    return {'id': entry_id, 'kind': 'data', 'files': files, **members}


def scans(*paths):
    return [{'path': path, 'format': 'xye', 'sha256': DIGEST} for path in paths]


def test_listing_puts_the_learning_order_first_and_the_rest_by_id():
    text = index_text(
        entry('e', order=2),
        entry('d', order=None),
        entry('c', order=0),
        entry('b'),
        entry('a', order=1),
    )
    listed = [row['id'] for row in edi.load_collection(text).listing()]
    assert listed == ['c', 'a', 'e', 'b', 'd'], (
        'Entries with an order come first by that order, then those without one by id'
    )


def test_entry_of_several_files_keeps_them_in_index_order():
    paths = ['series/scan_1.xye', 'series/scan_2.xye', 'series/scan_3.xye']
    found = edi.load_collection(index_text(entry(files=scans(*paths)))).find('witness')
    assert [file['path'] for file in found['files']] == paths, (
        'Every file of the entry is read, in the order of the index'
    )


@pytest.mark.parametrize(
    ('members', 'reason'),
    [
        ({'order': 1.5}, 'order'),
        ({'order': -1}, 'order'),
        ({'cell': [3.9, 3.9, 3.9, 90, 90]}, 'cell'),
        ({'files': []}, 'no files'),
        ({'files': [{'path': '../scan.xye', 'format': 'xye'}]}, 'path'),
        ({'files': [{'path': 'scan.xye'}]}, 'format'),
        ({'files': [{'path': 'scan.xye', 'format': 'xye', 'sha256': 'abc'}]}, 'sha256'),
        ({'files': [{'path': 'scan.xye', 'format': 'xye', 'bytes': 0.5}]}, 'bytes'),
        ({'files': scans('one/a.xye', 'two/b.xye')}, 'folder'),
        ({'files': scans('one/a.xye', 'one/a.xye')}, 'twice'),
    ],
    ids=[
        'order-fraction',
        'order-negative',
        'cell-of-five',
        'no-files',
        'path-outside',
        'no-format',
        'short-digest',
        'size-fraction',
        'two-folders',
        'same-file-twice',
    ],
)
def test_refused_entry_is_named_with_the_reason(members, reason):
    with pytest.raises(ValueError, match=rf'entry witness\b.*{reason}'):
        edi.load_collection(index_text(entry(**members)))
