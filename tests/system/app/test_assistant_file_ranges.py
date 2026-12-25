"""Read byte ranges of attached text files through the running assistant."""

import json
import os
from pathlib import Path

import pytest

from tests.system.py import test_e11_t5_dev_native_integration as native

# utf8.cif is 15 bytes: '#' 0, space 1, 'é' 2-3, '€' 4-6, line break 7, 'data_x' 8-13 and a last
# line break 14. latin.cif is 51 characters of one byte each. The one 'a' in front of long.cif puts
# every 'é' at an odd byte, so one of them lies across two of the 65536-byte blocks that are read.
TEXTS = {
    'utf8.cif': ('# é€\ndata_x\n', 'utf-8'),
    'latin.cif': ('# Élément témoin\ndata_silicon\n_cell_length_a 5.431\n', 'iso-8859-1'),
    'long.cif': ('a' + 'é' * 100000 + '\n', 'utf-8'),
}
# case: (file, offset, max_bytes)
READS = {
    'whole': ('utf8.cif', 0, 15),
    'trimmed': ('utf8.cif', 0, 3),
    'middle': ('utf8.cif', 2, 5),
    'inside': ('utf8.cif', 3, 4),
    'small': ('utf8.cif', 4, 2),
    'past': ('utf8.cif', 16, 4),
    'latin': ('latin.cif', 2, 1),
    'long': ('long.cif', 0, 3),
}
# case: (text, start, end, total_bytes), counted by hand from the UTF-8 and ISO 8859-1 tables
RETURNED = {
    'whole': ('# é€\ndata_x\n', 0, 15, 15),
    'trimmed': ('# ', 0, 2, 15),
    'middle': ('é€', 2, 7, 15),
    'latin': ('É', 2, 3, 51),
    'long': ('aé', 0, 3, 200002),
}
# case: words of the refusal, a pin of today's messages
REFUSED = {
    'inside': 'inside a character',
    'small': 'too small for the next character',
    'past': 'past the end of the file',
    'unknown': 'No attached file has this file_id',
    'scope-unknown': 'does not match an input scope',
}


@pytest.fixture(scope='module')
def range_reads(tmp_path_factory):
    root = tmp_path_factory.mktemp('assistant-file-ranges')
    binary = Path(
        os.environ.get(
            'EDI_ASSISTANT_UI_PROBE',
            native.ROOT
            / 'build/app/assistant-ui-probe'
            / (
                'assistant_real_owner_probe.exe'
                if os.name == 'nt'
                else 'assistant_real_owner_probe'
            ),
        )
    )
    actor = native.MainActor(binary, root, {'turns': [[]]}, False)
    try:
        for name, (text, encoding) in TEXTS.items():
            (root / name).write_bytes(text.encode(encoding))
        token = actor.begin_current_file_selection()
        response = actor.command(
            'selected_add', token=token, paths=[str(root / name) for name in TEXTS]
        )['reply']
        assert response['added'], 'Attach the text files through the app selection'
        attached = {row['name']: row['id'] for row in actor.last['ui']['selected_files']}
        assert attached.keys() == set(TEXTS), 'The assistant receives the identity of each file'
        calls = [
            native.tool_call(
                'read_selected_file', case, file_id=attached[name], offset=offset, max_bytes=size
            )
            for case, (name, offset, size) in READS.items()
        ]
        calls.extend([
            native.tool_call(
                'read_selected_file', 'unknown', file_id='no-such-file', offset=0, max_bytes=8
            ),
            native.tool_call('acquire_inputs', 'scope-unknown', scope_id='no-such-scope'),
        ])
        cases = [*READS, 'unknown', 'scope-unknown']
        actor.configure_turns([calls])
        actor.connect()
        actor.request('Read the attached files in parts.')
        actor.until(
            lambda row: len(actor.responses()) == len(cases) and row['ui']['state'] == 'idle',
            seconds=30,
        )
        yield dict(zip(cases, actor.responses(), strict=True))
    finally:
        actor.close()


@pytest.mark.parametrize('case', sorted(RETURNED))
def test_range_is_returned_in_whole_characters(range_reads, case):
    text, start, end, total = RETURNED[case]
    data = native.native_result(range_reads[case])['selected_text']
    assert data['text'] == text, 'Return exactly the characters that lie whole inside the range'
    assert (data['start'], data['end'], data['next_offset']) == (start, end, end), (
        'Report the byte extent of the returned characters'
    )
    assert data['total_bytes'] == total, 'Report the size of the attached file'
    assert data['eof'] == (end == total), 'Say whether the range reaches the end of the file'
    assert data['complete'] == (start == 0 and end == total), 'Say whether it is the whole file'


@pytest.mark.parametrize('case', sorted(REFUSED))
def test_unusable_request_is_refused_with_its_reason(range_reads, case):
    result = range_reads[case]['result']
    payload = json.loads(result['contentItems'][0]['text'])
    assert not result['success'] and 'selected_text' not in payload, (
        'A request that names no readable range or input returns no text'
    )
    assert REFUSED[case] in payload.get('message', ''), (
        f'The refusal says what was wrong: {payload}'
    )
