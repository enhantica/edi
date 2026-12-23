# SPDX-License-Identifier: BSD-3-Clause
"""The records of FullProf's resolution file: their order when written, their meaning when read.

An expected record is typed in from the fields of the experiment, in the column order of FullProf's
manual. The wording of a refusal is a pin of today's output.
"""

from re import escape

import edi
import pytest
from fixtures import instrument_cif_source as native

_COEFFICIENT = '_instrument.setup_polarization_coefficient'
_MONOCHROMATOR = '_instrument.setup_monochromator_twotheta'
_FCJ = {
    '_peak_profile.function': 'cwl_tch_pseudo_voigt_fcj',
    '_instrument_profile.asym_fcj_sl': 0.02,
    '_instrument_profile.asym_fcj_dl': 0.03,
}
# One wavelength and no polarization, which every constant-wavelength file can hold.
_PLAIN = {native.SECOND: 0, native.RATIO: 0, _COEFFICIENT: 0}
_CW_LAW = native.CW_LAW | native.sample_terms(False)
_CW_TABLE = native.CW_TERMS | native.CW_TABLE | native.sample_terms(False) | _PLAIN
_TOF_LAW = native.TOF_LAW | native.sample_terms(True)
_TOF_TABLE = native.TOF_WIDTHS | native.TOF_RATES | native.TOF_TABLE | native.sample_terms(True)
_CROSSOVER = (
    native.CROSSOVER
    | native.sample_terms(True)
    | dict.fromkeys([*native.TOF_RATES, native.QUADRATIC], 0)
    | {'_instrument.calib_d_to_tof_thermal_offset': 0}
)


def _bank(fields, knots=None):
    return edi.ExperimentFactory.from_cif_str(native.cif_text(fields, knots or {}))


def _same_word(written, expected):
    return written == expected or float(written) == pytest.approx(float(expected))


@pytest.mark.parametrize(
    ('fields', 'knots', 'expected'),
    [
        # Cthm is cos^2 of the monochromator angle, 1/4 at 60 degrees.
        pytest.param(
            _CW_LAW | _FCJ | {_COEFFICIENT: 0.5, _MONOCHROMATOR: 60},
            {},
            [
                'WAVE 1.01 1.043 0.32',
                'CTHM 0.25',
                'PROF 7 0 0 0',
                'ASYM 0.02 0.03',
                '0.012 0 0.028 0.02 0.014 0.031',
                'JOBT xray',
            ],
            id='wavelength-law',
        ),
        # The counted rows come first; one wavelength is given twice with the ratio 0.
        pytest.param(
            _CW_TABLE,
            native.CW_KNOTS | {'centre_shift': (0, 0)},
            ['2', '10 0.25 0.05', '170 0.47 0.13', 'WAVE 1.01 1.01 0', 'JOBT xray'],
            id='wavelength-table',
        ),
        pytest.param(
            _TOF_LAW,
            {},
            [
                'NPROF 9',
                'D2TOF 2940 1.4 0 0',
                'TWOTH 92',
                'SIGMA 4 3 25',
                'GAMMA 0.12 0.36 2',
                'ALFBE 0.30 0.22 0.15 0.09',
                'END',
            ],
            id='flight-law',
        ),
        pytest.param(
            _CROSSOVER,
            {},
            [
                'NPROF 10',
                'D2TOF 2940 0',
                'D2TOT 3010 9 1.264 2.363',
                'TWOTH 92',
                'SIGMA 4 3 25',
                'GAMMA 0.12 0.36 2',
                'ALFBE 1.4705 2.483 -0.8533 9.298',
                'ALFBT 7.387 27.18 4.0124 4.733',
                'END',
            ],
            id='flight-crossover',
        ),
        pytest.param(
            _TOF_TABLE,
            native.TOF_KNOTS,
            [
                'NPROF 9',
                'D2TOF 2940 1.4 0 0',
                'TWOTH 92',
                'LIST_SIG_GAM_ALF_BET_SHIFT 2',
                '0.3 64 1.5 0.31 0.25 -0.6',
                '1.5 81 2.5 0.29 0.23 2.5',
                'END',
            ],
            id='flight-table',
        ),
    ],
)
def test_written_records_follow_fullprof_order(tmp_path, fields, knots, expected):
    target = tmp_path / 'bank.irf'
    _bank(fields, knots).save_instrument_file(str(target))
    # The first line is the title of the file.
    lines = target.read_text(encoding='utf-8').splitlines()[1:]
    records = [line.split() for line in lines if not line.startswith('!')]
    assert len(records) == len(expected), records
    for record, row in zip(records, expected, strict=True):
        words = row.split()
        assert len(record) == len(words), record
        assert all(map(_same_word, record, words)), (record, row)


@pytest.mark.parametrize(
    ('fields', 'knots', 'message'),
    [
        pytest.param(
            _CW_LAW | _PLAIN | {'_instrument_profile.broad_gauss_law': 'two_theta'},
            {},
            'FullProf has no Res for',
            id='mixed-laws',
        ),
        pytest.param(
            _CW_LAW | _PLAIN | {_COEFFICIENT: 0.53},
            {},
            "this experiment's K is 0.53",
            id='other-polarization',
        ),
        pytest.param(
            _CW_LAW | _PLAIN | _FCJ | {'_instrument_profile.asym_fcj_dl': 0},
            {},
            'a single nonzero FCJ aperture',
            id='one-aperture',
        ),
        pytest.param(_CW_TABLE, native.CW_KNOTS, 'no peak shift column', id='table-shift'),
    ],
)
def test_a_file_that_cannot_hold_the_resolution_is_not_written(tmp_path, fields, knots, message):
    target = tmp_path / 'bank.irf'
    with pytest.raises(native.ERRORS, match=escape(message)):
        _bank(fields, knots).save_instrument_file(str(target))
    assert not target.exists()


_WIDTHS = '0.012 0.001 0.028 0.02 0.014 0.031\n'
_KEYED = 'UVWXYZ 120 1 0.028 200 1.4 0.031\n'
_ROWS = '10 0.25 0.05\n170 0.47 0.13\n'
_FLIGHT = (
    'NPROF 9\n'
    'TOFRG 1000 5 20000\n'
    'D2TOF 2950 1.5\n'
    'TWOTH 91\n'
    'SIGMA 5 3.5 26\n'
    'GAMMA 0.13 0.37 2.1\n'
    'ALFBE 0.31 0.23 0.16 0.1\n'
    'END\n'
)
_FLIGHT_CROSSOVER = (
    'NPROF 10\n'
    'TOFRG 1000 5 20000\n'
    'D2TOF 2940 0\n'
    'D2TOT 3010 9 1.264 2.363\n'
    'TWOTH 92\n'
    'SIGMA 4 3 25\n'
    'GAMMA 0.12 0.36 2\n'
    'ALFBE 1.4705 2.483 -0.8533 9.298\n'
    'ALFBT 7.387 27.18 4.0124 4.733\n'
    'END\n'
)


def _receiver(tof):
    if tof:
        return _bank(_TOF_LAW)
    xray_only = {*_PLAIN, _MONOCHROMATOR}
    fields = {tag: value for tag, value in _CW_LAW.items() if tag not in xray_only}
    return _bank(fields | {'_experiment_type.radiation_probe': 'neutron'})


# None of these files says in its heading which Res it is: its records do. The heading of the file
# written back names the Res it was read with.
@pytest.mark.parametrize(
    ('text', 'tof', 'res'),
    [
        pytest.param(_WIDTHS, False, 1, id='six-widths'),
        pytest.param('Bench 2\n' + _WIDTHS, False, 1, id='title-then-widths'),
        pytest.param('IRFTYPE TCH_pV_IRF3\n' + _KEYED, False, 3, id='named-law'),
        pytest.param('2\n' + _ROWS, False, 4, id='bare-table'),
        pytest.param('N_POINTS 2\n' + _ROWS, False, 4, id='counted-table'),
        pytest.param(_FLIGHT, True, 5, id='flight'),
        pytest.param(_FLIGHT_CROSSOVER, True, 6, id='flight-crossover'),
        # A note after the first record is a comment of the bank.
        pytest.param(
            _FLIGHT.replace('TWOTH', '! IRESO=6\nTWOTH'), True, 5, id='note-inside-the-bank'
        ),
        # What stands after the last END is not read.
        pytest.param(_FLIGHT + 'Measured at 300 K\n', True, 5, id='text-after-the-end'),
    ],
)
def test_records_tell_the_resolution_type(tmp_path, text, tof, res):
    source, target = tmp_path / 'bank.irf', tmp_path / 'written.irf'
    source.write_text(text, encoding='utf-8')
    bank = _receiver(tof)
    bank.load_instrument_file(str(source))
    bank.save_instrument_file(str(target))
    heading = target.read_text(encoding='utf-8').splitlines()[1]
    assert f'(Res={res})' in heading or f'IRESO={res} ' in heading


@pytest.mark.parametrize(
    ('text', 'message'),
    [
        pytest.param('! IRESO=7\n' + _WIDTHS, "invalid FullProf Res '7'", id='unknown-res'),
        pytest.param(
            '! IRESO=5\n' + _WIDTHS,
            'Res=5 is a time-of-flight file, and this one is not',
            id='flight-res-of-a-wavelength-file',
        ),
        pytest.param(
            '! IRESO=1\n' + _FLIGHT,
            'Res=1 is a constant-wavelength file, and this one is not',
            id='wavelength-res-of-a-flight-file',
        ),
        pytest.param(
            'Bench 2\nBench 2\n' + _WIDTHS, 'unsupported record Bench', id='second-title'
        ),
    ],
)
def test_a_heading_that_contradicts_the_records_is_refused(tmp_path, text, message):
    source = tmp_path / 'bank.irf'
    source.write_text(text, encoding='utf-8')
    with pytest.raises(native.ERRORS, match=escape(message)):
        _receiver(tof=False).load_instrument_file(str(source))
