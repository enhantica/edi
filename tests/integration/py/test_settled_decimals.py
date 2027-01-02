"""The record of changed digits puts back those alone, so the frozen pins still see the rest."""

import hashlib
import json

import pytest

from tests.fixtures.project_save import settled_decimals

LOOP = 'loop_\n_linked_structure.structure_id\n_linked_structure.weight_fraction\n'
BEFORE = f'data_e\n{LOOP}a 0.8080578905256854\n'.encode()
AFTER = f'data_e\n{LOOP}a 0.808058\n'.encode()


def test_recorded_digits_are_put_back_and_any_other_byte_keeps_its_change(tmp_path, monkeypatch):
    changes = settled_decimals.changes_between(BEFORE, AFTER)
    record = tmp_path / 'record.json'
    record.write_text(json.dumps({'files': {hashlib.sha256(AFTER).hexdigest(): changes}}))
    monkeypatch.setattr(settled_decimals, 'PATH', record)
    assert settled_decimals.earlier(AFTER) == BEFORE, 'The recorded digits give the frozen bytes'
    other = AFTER.replace(b'data_e', b'data_f')
    assert settled_decimals.earlier(other) == other, 'A file with another change stays as it is'


@pytest.mark.parametrize(
    ('name', 'before', 'after'),
    [
        ('_linked_structure.weight_fraction', '0.8080578905256854', '0.808057'),
        ('_expanded_atom_site.cartn_x', '0.0001', '0'),
        ('_expanded_atom_site.cartn_x', '1.25', '1.2500001'),
        ('_cell.length_a', '0.0000000000000001', '0'),
    ],
    ids=['another-rounding', 'a-place', 'another-place', 'another-item'],
)
def test_no_other_change_can_be_recorded(name, before, after):
    with pytest.raises(AssertionError, match=name.replace('.', r'\.')):
        settled_decimals.check(name, before, after)
