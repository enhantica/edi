"""Data blocks of one CIF instrument file: repeated codes and MAUD blocks beside native ones."""

from __future__ import annotations

import edi
import pytest

from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_source_banks as banks

NATIVE = native.cif_text(native.CW_LAW, {})
WAVELENGTH = native.CW_LAW[native.WAVELENGTH]


def receiver():
    return edi.ExperimentFactory.from_cif_str(
        native.cif_text(native.CW_LAW | {native.WAVELENGTH: 1}, {})
    )


def write(folder, text):
    source = folder / 'source.cif'
    source.write_text(text, encoding='ascii', newline='\n')
    return str(source)


def refusal(source, bank=''):
    with pytest.raises(native.ERRORS) as error:
        receiver().load_instrument_file(source, bank)
    return str(error.value)


def loaded_wavelength(source, bank):
    experiment = receiver()
    experiment.load_instrument_file(source, bank)
    return experiment.instrument.setup_wavelength.value


def test_codes_equal_without_case_refuse_only_their_own_banks(tmp_path):
    # CIF 1.1 and CIF 2.0 compare block codes without regard to case.
    source = write(
        tmp_path, ''.join(banks.named_block(name, NATIVE) for name in ('PEARL', 'pearl', 'other'))
    )
    for name in ('PEARL', 'pearl'):
        message = refusal(source, name)
        assert f'the data block code {name} is given twice' in message, (
            f'The error must name the repeated code {name}, received {message!r}.'
        )
    assert loaded_wavelength(source, 'other') == WAVELENGTH, (
        'A block with a code of its own must stay readable beside the repeated ones.'
    )


def test_repeated_code_refuses_a_file_of_maud_blocks(tmp_path):
    device = banks.maud_device('tube', wavelength=1.054, active=False)
    message = refusal(write(tmp_path, 'data_tube\n' + device + 'data_TUBE\n' + device), '1')
    assert 'the data block code tube is given twice' in message, (
        f'The error must name the repeated code, received {message!r}.'
    )


def test_unreadable_maud_block_leaves_the_native_bank_readable(tmp_path):
    device = banks.maud_device('tube', wavelength=1.054, active=False)
    device = device.replace("'Caglioti PV'", "'Unsupported model'")
    source = write(tmp_path, banks.named_block('native', NATIVE) + 'data_tube\n' + device)
    message = refusal(source, 'tube')
    assert 'Unsupported model' in message, (
        f'The error must name the model that is not read, received {message!r}.'
    )
    assert loaded_wavelength(source, 'native') == WAVELENGTH, (
        'The native block must stay readable beside a MAUD block that is refused.'
    )


@pytest.mark.parametrize(('place', 'wavelength'), [(1, 0.98), (2, 1.054)])
def test_maud_instruments_of_one_block_are_named_by_block_and_place(tmp_path, place, wavelength):
    devices = ''.join(
        banks.maud_device(name, wavelength=value, active=False)
        for name, value in (('first', 0.98), ('second', 1.054))
    )
    source = write(tmp_path, banks.named_block('native', NATIVE) + 'data_tube\n' + devices)
    assert loaded_wavelength(source, f'tube/{place}') == wavelength, (
        'Each MAUD instrument must be a bank named by its block and its place there.'
    )


def test_file_without_an_instrument_block_is_refused(tmp_path):
    message = refusal(write(tmp_path, native.PHASE))
    assert 'no data block describing an instrument' in message, (
        f'The error must say that no block describes an instrument, received {message!r}.'
    )
