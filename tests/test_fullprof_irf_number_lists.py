# SPDX-License-Identifier: BSD-3-Clause
"""The numbers of one record of FullProf's resolution file, in Fortran's free format.

Fortran's list-directed input gives the rules: values stand apart by blanks or by one comma,
`r*c` is r copies of c, `r*` and an empty field are null values, and a slash ends the record. The
repeat count is an integer above 0 without a sign. The wording of a refusal and the largest count
are pins of today's output.
"""

from re import escape

import edi
import pytest
from fixtures import instrument_cif_source as native

_XRAY_ONLY = {
    native.SECOND,
    native.RATIO,
    '_instrument.setup_polarization_coefficient',
    '_instrument.setup_monochromator_twotheta',
}
_NULL = 'a null value (an empty field between commas) is no number'


def _receiver():
    fields = {tag: value for tag, value in native.CW_LAW.items() if tag not in _XRAY_ONLY}
    fields |= native.sample_terms(False) | {'_experiment_type.radiation_probe': 'neutron'}
    return edi.ExperimentFactory.from_cif_str(native.cif_text(fields, {}))


# The record is the row of the six widths U V W X Y Z.
@pytest.mark.parametrize(
    ('record', 'widths'),
    [
        pytest.param('6*0.02', [0.02] * 6, id='one-repeat'),
        pytest.param('2*0.012 0.028 3*0.02', [0.012, 0.012, 0.028, 0.02, 0.02, 0.02], id='mixed'),
        pytest.param('02*0.012,4*2D-2', [0.012, 0.012, 0.02, 0.02, 0.02, 0.02], id='zero-padded'),
        pytest.param(
            '0.01 0.02 ,0.03, 0.04 , 0.05\t0.06,',
            [0.01, 0.02, 0.03, 0.04, 0.05, 0.06],
            id='commas',
        ),
        pytest.param(
            '0.01 0.02 0.03 0.04 0.05 0.06/ 7 seven',
            [0.01, 0.02, 0.03, 0.04, 0.05, 0.06],
            id='text-after-the-slash',
        ),
    ],
)
def test_a_record_gives_its_numbers(tmp_path, record, widths):
    source, target = tmp_path / 'bank.irf', tmp_path / 'written.irf'
    source.write_text(f'! IRESO=1\n{record}\n', encoding='utf-8')
    bank = _receiver()
    bank.load_instrument_file(str(source))
    bank.save_instrument_file(str(target))
    # The written file holds one row without a keyword, the widths; its first line is the title.
    lines = target.read_text(encoding='utf-8').splitlines()[1:]
    (row,) = [line.split() for line in lines if line.strip()[:1] in set('+-.0123456789')]
    assert [float(word) for word in row] == pytest.approx(widths)


@pytest.mark.parametrize(
    ('record', 'message'),
    [
        pytest.param('0*0.02', "'0*0.02' is not a repeat count and a value", id='zero-count'),
        pytest.param('+6*0.02', "'+6*0.02' is not a repeat count and a value", id='signed-count'),
        pytest.param(
            '6.0*0.02', "'6.0*0.02' is not a repeat count and a value", id='decimal-count'
        ),
        pytest.param('0.01 *0.02', "'*0.02' is not a repeat count and a value", id='no-count'),
        pytest.param(
            '1001*0.02', "'1001*0.02' is not a repeat count and a value", id='count-above-1000'
        ),
        pytest.param('0.01 5*', "'5*' gives null values, no numbers", id='repeated-null'),
        pytest.param('6*x', "'x' is not a number", id='repeated-text'),
        pytest.param('2*3*0.02', "'3*0.02' is not a number", id='two-counts'),
        pytest.param(', 0.02', _NULL, id='comma-first'),
        pytest.param('0.01, ,0.02', _NULL, id='two-commas'),
        pytest.param('0.01, / 0.02', _NULL, id='comma-then-slash'),
    ],
)
def test_a_record_that_is_no_list_of_numbers_is_refused(tmp_path, record, message):
    source = tmp_path / 'bank.irf'
    source.write_text(f'! IRESO=1\n{record}\n', encoding='utf-8')
    with pytest.raises(native.ERRORS, match=escape(f'bank.irf:2: {message}')):
        _receiver().load_instrument_file(str(source))
