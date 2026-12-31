# SPDX-License-Identifier: BSD-3-Clause
"""What the reader of GSAS-II's .instprm refuses, and the line of the file it points to.

Each case adds lines written by hand to an instrument that reads. What is refused follows from
GSAS-II's own reader: records are name:value split at semicolons, a comment after a bank's records
ends the bank, a comment naming Bank starts one with its number, and the lines inside a triple
quote are the item's value. The lines are counted by hand, from 1. The wording is a pin of today's
output.
"""

from __future__ import annotations

from re import escape

import edi
import pytest

TITLE = '#GSAS-II instrument parameter file'
ITEMS = (
    'Type:PNC',
    'Lam:1.5',
    'Zero:0.1',
    'U:200',
    'V:-100',
    'W:150',
    'X:0',
    'Y:2',
    'Z:0',
    'SH/L:0',
)
OTHER_ITEMS = tuple(item.replace('Lam:1.5', 'Lam:2.4') for item in ITEMS)

# The lines added after a bank's last item, the place of the refused one among them, its text.
FAULTS = [
    pytest.param(['Azimuth:0;;'], 1, 'an empty record', id='empty-record'),
    pytest.param([''], 1, 'an empty record', id='blank-line'),
    pytest.param(['Azimuth 0'], 1, 'an item is name:value', id='no-colon'),
    pytest.param(['Azimuth:0', 'W:150'], 2, 'a repeated item W', id='repeated-item'),
    pytest.param(
        ['# a note', 'Azimuth:0'],
        2,
        'an item after a comment: GSAS-II stops reading a bank at a comment',
        id='item-after-comment',
    ),
    pytest.param(
        ["pdabc:'''1,2", "3,4'''"],
        1,
        'a multi-line item (a pdabc look-up table) is not read',
        id='multi-line-item',
    ),
    pytest.param(
        ['pdabc:"""1,2'],
        1,
        'a multi-line item (a pdabc look-up table) is not read',
        id='multi-line-item-left-open',
    ),
    pytest.param(['Bank:two'], 1, 'the Bank item two is not a bank number', id='bank-item'),
    pytest.param(['Q:1'], 1, 'unknown PNC item Q', id='unknown-item'),
    pytest.param(['Azimuth:east'], 1, "Azimuth 'east' is not a number", id='not-a-number'),
    pytest.param(['Azimuth 0', 'W:150'], 1, 'an item is name:value', id='first-of-two-faults'),
]


def _write(path, *lines):
    path.write_text('\n'.join(lines) + '\n', encoding='ascii')
    return str(path)


def _receiver():
    return edi.ExperimentFactory.from_scratch(
        name='bank', beam_mode='constant wavelength', radiation_probe='neutron'
    )


def _wavelength(source, bank=None):
    experiment = _receiver()
    experiment.load_instrument_file(source, bank)
    return experiment.instrument.setup_wavelength.value


@pytest.mark.parametrize(('added', 'place', 'message'), FAULTS)
def test_fault_refuses_a_file_without_bank_headers(tmp_path, added, place, message):
    source = _write(tmp_path / 'one.instprm', TITLE, *ITEMS, *added)
    # The title and ten items stand before the added lines.
    with pytest.raises(edi.IoError, match=escape(f'{source}:{11 + place}: {message}') + '$'):
        _receiver().load_instrument_file(source)


@pytest.mark.parametrize(('added', 'place', 'message'), FAULTS)
def test_fault_refuses_only_its_own_bank(tmp_path, added, place, message):
    source = _write(
        tmp_path / 'two.instprm', TITLE, '#Bank 1:', *ITEMS, '#Bank 2:', *OTHER_ITEMS, *added
    )
    # The title, two headers and twice ten items stand before the added lines.
    with pytest.raises(ValueError, match=escape(f'{source}:{23 + place}: {message}') + '$'):
        _receiver().load_instrument_file(source, '2')
    assert _wavelength(source, '1') == 1.5, 'The other bank of the file must still load.'


@pytest.mark.parametrize(
    ('lines', 'line', 'message'),
    [
        (ITEMS, 1, 'not a GSAS-II instrument parameter file'),
        ((TITLE,), 1, 'the file holds no items'),
        ((TITLE, *ITEMS, '#Bank 2:', *ITEMS), 1, 'an item outside a #Bank section'),
        (
            (TITLE, '#Bank 1:', *ITEMS, '#Bank two:', *ITEMS),
            13,
            'a bank header without a bank number: #Bank two:',
        ),
        ((TITLE, '#Bank', *ITEMS), 2, 'a bank header without a bank number: #Bank'),
    ],
    ids=['no-title', 'no-items', 'items-before-a-header', 'header-in-words', 'header-alone'],
)
def test_fault_refuses_the_whole_file(tmp_path, lines, line, message):
    source = _write(tmp_path / 'file.instprm', *lines)
    with pytest.raises(edi.IoError, match=escape(f'{source}:{line}: {message}') + '$'):
        _receiver().load_instrument_file(source, '1')


def test_lines_inside_a_triple_quote_start_no_bank(tmp_path):
    # The quoted header is part of the first bank's item, so the file has one bank 2.
    quoted = ("pdabc:'''1,2", '#Bank 2:', "3,4'''")
    source = _write(
        tmp_path / 'quoted.instprm', TITLE, '#Bank 1:', *ITEMS, *quoted, '#Bank 2:', *OTHER_ITEMS
    )
    assert _wavelength(source, '2') == 2.4, 'The bank after the quoted lines must load.'


def test_a_comment_ends_its_own_bank_only(tmp_path):
    source = _write(
        tmp_path / 'notes.instprm',
        TITLE,
        '#Bank 1:',
        '# before the first item',
        *ITEMS,
        '# after the last item',
        '#Bank 2:',
        *OTHER_ITEMS,
    )
    assert _wavelength(source, '1') == 1.5, 'A comment before the items must not end the bank.'
    assert _wavelength(source, '2') == 2.4, 'A comment must not close the bank after it.'
