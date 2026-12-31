# SPDX-License-Identifier: BSD-3-Clause
"""Two entries of a collection whose files have the same name, each in its own folder."""

import hashlib
import json
from pathlib import Path

import edi
import pytest

D20, D1B = '# D20 scan\n1 2 3\n', '# D1B scan\n4 5 6\n'


def collection(folder, *, digests):
    entries = []
    for instrument, text in (('d20', D20), ('d1b', D1B)):
        (folder / instrument).mkdir(parents=True)
        (folder / instrument / 'scan.xye').write_text(text, encoding='utf-8', newline='\n')
        file = {'path': f'{instrument}/scan.xye', 'format': 'xye'}
        if digests:
            file |= {'bytes': len(text), 'sha256': hashlib.sha256(text.encode()).hexdigest()}
        entries.append({'id': f'scan-{instrument}', 'kind': 'data', 'files': [file]})
    (folder / 'index.json').write_text(
        json.dumps({'schema': 'edi-data-index/1', 'entries': entries}), encoding='utf-8'
    )
    return folder


@pytest.mark.parametrize('digests', [False, True])
def test_file_of_another_entry_is_neither_taken_nor_replaced(tmp_path, digests):
    source = collection(tmp_path / 'collection', digests=digests)
    first = edi.download_data('scan-d20', tmp_path / 'data', source=source)
    with pytest.raises(ValueError, match="can be the file of 'scan-d20'"):
        edi.download_data('scan-d1b', tmp_path / 'data', source=source)
    assert Path(first).read_text(encoding='utf-8') == D20, "the first entry's file is unchanged"


def test_other_destination_and_overwrite_give_the_entry_asked_for(tmp_path):
    source = collection(tmp_path / 'collection', digests=False)
    edi.download_data('scan-d20', tmp_path / 'data', source=source)
    apart = edi.download_data('scan-d1b', tmp_path / 'apart', source=source)
    assert Path(apart).read_text(encoding='utf-8') == D1B, 'another folder takes the second entry'
    same = edi.download_data('scan-d1b', tmp_path / 'data', source=source, overwrite=True)
    assert Path(same).read_text(encoding='utf-8') == D1B, 'overwrite puts the entry asked for'


def test_own_file_shown_by_its_digest_is_kept(tmp_path):
    source = collection(tmp_path / 'collection', digests=True)
    first = edi.download_data('scan-d20', tmp_path / 'data', source=source)
    (source / 'd20' / 'scan.xye').unlink()  # a second read of the collection would fail
    assert edi.download_data('scan-d20', tmp_path / 'data', source=source) == first, (
        'a file whose digest matches is kept and not read again'
    )
