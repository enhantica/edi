"""Generated admissible instrument records and atomic refusal of one-edit mutations."""

from __future__ import annotations

import gemmi
import pytest

from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_grammar as grammar
from tests.fixtures import instrument_record_accounting as records
from tests.fixtures import instrument_source_banks as banks


@pytest.mark.parametrize('specimen', [*grammar.CASES, *records.CASES], ids=lambda case: case.name)
def test_instrument_grammar_admission(tmp_path, specimen):
    case = specimen.source
    source = banks.source_path(tmp_path, case)
    source.write_bytes(case.text.encode('utf-8'))
    before, after = tmp_path / 'before', tmp_path / 'after'
    project = banks.project(case, banks.receiver_fields(case), {})
    project.save_as(before)
    original = native.disk_snapshot(before), native.file_snapshot(source)
    receiver = project.experiments['bank']
    error = None
    try:
        receiver.load_instrument_file(str(source), case.bank)
    except native.ERRORS as refusal:
        error = refusal

    project.save_as(after)
    assert (native.disk_snapshot(before), native.file_snapshot(source)) == original, (
        'Reading an instrument source must leave the saved project and source intact.'
    )
    if specimen.refuse:
        preserved = native.experiment_bytes(after) == native.experiment_bytes(before)
        assert error is not None and preserved, (
            f'Malformed {case.name} must refuse the whole source and leave the live instrument '
            'intact. '
            f'Refusal: {error!s}; receiver preserved: {preserved}.'
        )
        return

    assert error is None, (
        f'Conforming {case.name} must load with its authored calibration: {error!s}.'
    )
    saved = native.experiment_bytes(after).decode('utf-8')
    expected_bank = case.expected_bank
    if not expected_bank.isascii():
        # Gemmi's CIF 1.1 reader requires ASCII. Assert the exact saved bank
        # through a sentinel before checking the numeric fields with Gemmi.
        saved = saved.replace(expected_bank, 'unicode_bank')
        expected_bank = 'unicode_bank'
    block = gemmi.cif.read_string(saved).sole_block()
    if expected_bank:
        assert banks.token(block, '_instrument_file.bank') == expected_bank, (
            f'{case.name} must retain the selected bank identifier.'
        )
    assert banks.token(block, '_instrument_file.format') == case.format, (
        f'{case.name} must be admitted by its declared instrument format.'
    )
    assert block.find_value('_instrument_file.locked') is None, (
        f'{case.name} must omit the retired lock from the saved calibration.'
    )
    assert (
        receiver.microstructure['phase'].size_gauss.value == 0.023
        and receiver.microstructure['phase'].size_gauss.free
    ), 'Reading a conforming source must leave the receiving sample width and free flag intact.'
    banks.assert_values(case, banks.expected_fields(case), block, banks.experiment_block(before))
