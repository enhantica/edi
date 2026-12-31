# SPDX-License-Identifier: BSD-3-Clause
"""Values and refusals of the records one bank of a GSAS instrument parameter file holds."""

import math
import re
import shutil
from pathlib import Path

import edi
import pytest
from fixtures import instrument_cif_source as native

# Time-of-flight profile function 1: alpha 0 and 1, beta 0 and 1, sigma 0, 1 and 2, in the order of
# the GSAS manual.
_TOF = """INS   BANK  1
INS   HTYPE   PNTR
INS   FPATH1    95.0
INS  1 ICONS   2950.5     -1.25       7.5
INS  1BNKPAR     1.0      91.0
INS  1PRCF      1    7   0.001000
INS  1PRCF 1   0.31   0.16   0.23   0.1
INS  1PRCF 2   26   3.5   5
"""
# Constant-wavelength profile function 3: GU GV GW GP, then LX LY S/L H/L.
_CW = """INS   BANK  1
INS   HTYPE   PXCR
INS  1 IRAD     3
INS  1 ICONS  1.540500  1.544300   -3.7000         0    0.7000    0    0.5000
INS  1PRCF      3    8   0.001000
INS  1PRCF 1   120   -20   260   0
INS  1PRCF 2   2.3   2.8   0.011   0.012
"""
_ITYP = 'INS  1I ITYP    1    1.0   500.0\n'
_COEFFICIENTS = ''.join(
    f'INS  1{name}{row}   1.0   2.0   3.0   4.0\n'
    for name in ('ICOFF', 'IECOF')
    for row in (1, 2, 3)
)
# The correlations stand in fields of six columns: ten on rows 1 to 7, eight on row 8.
_CORRELATIONS = ''.join(
    f'INS  1IECOR{row}' + '   0.0' * (8 if row == 8 else 10) + '\n' for row in range(1, 9)
)


def _load(folder, text, *, tof):
    if tof:
        fields = native.TOF_LAW | native.sample_terms(True)
    else:
        fields = native.CW_LAW | {
            '_scattering_source.xray_form_factor': 'it1992',
            '_scattering_source.xray_dispersion': 'sasaki1989',
        }
    project = native.make_project(native.cif_text(fields, {}), tof=tof)
    source = folder / 'bank.prm'
    source.write_text(text, encoding='ascii')
    project.experiment.load_instrument_file(str(source))
    return project.experiment


def _edited(text, changes):
    for old, new in changes.items():
        assert text.count(old) == 1
        text = text.replace(old, new)
    return text


@pytest.mark.parametrize(
    'spectrum',
    [
        pytest.param('', id='no-spectrum'),
        pytest.param(_ITYP + _COEFFICIENTS + _CORRELATIONS, id='spectrum'),
    ],
)
def test_a_tof_bank_of_profile_1_takes_its_terms_in_the_manuals_order(tmp_path, spectrum):
    bank = _load(tmp_path, _TOF + spectrum, tof=True)
    assert bank.peak_profile.function == edi.PeakProfileTypeEnum.TOF_JORGENSEN
    instrument, profile = bank.instrument, bank.instrument_profile
    assert instrument.setup_twotheta_bank.value == pytest.approx(91)
    assert instrument.calib_d_to_tof_linear.value == pytest.approx(2950.5)
    assert instrument.calib_d_to_tof_quadratic.value == pytest.approx(-1.25)
    assert instrument.calib_d_to_tof_offset.value == pytest.approx(7.5)
    assert profile.rise_alpha_0.value == pytest.approx(0.31)
    assert profile.rise_alpha_1.value == pytest.approx(0.16)
    assert profile.decay_beta_0.value == pytest.approx(0.23)
    assert profile.decay_beta_1.value == pytest.approx(0.1)
    assert profile.broad_gauss_sigma_0.value == pytest.approx(26)
    assert profile.broad_gauss_sigma_1.value == pytest.approx(3.5)
    assert profile.broad_gauss_sigma_2.value == pytest.approx(5)


# With the polarization fraction P at azimuth A the factor is 1 - K + K cos^2(2 theta), where
# K = cos^2 A + (1 - 2 cos^2 A) P: 1 - P at 0 degrees and P at 90 degrees.
@pytest.mark.parametrize(('azimuth', 'polarization'), [(0, 0.3), (90, 0.7)])
def test_a_cw_bank_of_profile_3_takes_its_columns(tmp_path, azimuth, polarization):
    bank = _load(tmp_path, _CW + f'INS  1DETAZM  {azimuth:.1f}\n', tof=False)
    instrument, profile = bank.instrument, bank.instrument_profile
    assert instrument.setup_wavelength.value == pytest.approx(1.5405)
    assert instrument.setup_wavelength_2.value == pytest.approx(1.5443)
    assert instrument.setup_wavelength_2_to_1_ratio.value == pytest.approx(0.5)
    assert instrument.setup_polarization_coefficient.value == pytest.approx(polarization)
    # Centidegrees to degrees.
    assert instrument.calib_twotheta_offset.value == pytest.approx(-0.037)
    # A Gaussian variance in centidegrees squared, as the square of a full width at half maximum in
    # degrees.
    variance = 8 * math.log(2) / 10_000
    assert profile.broad_gauss_u.value == pytest.approx(120 * variance)
    assert profile.broad_gauss_v.value == pytest.approx(-20 * variance)
    assert profile.broad_gauss_w.value == pytest.approx(260 * variance)
    # LX goes with 1/cos(theta) and LY with tan(theta), which are Y and X here.
    assert profile.broad_lorentz_y.value == pytest.approx(0.023)
    assert profile.broad_lorentz_x.value == pytest.approx(0.028)
    assert profile.asym_fcj_sl.value == pytest.approx(0.011)
    assert profile.asym_fcj_dl.value == pytest.approx(0.012)


@pytest.mark.parametrize('displaced', [False, True])
def test_a_project_holds_the_sample_transparency_and_refuses_a_displacement(tmp_path, displaced):
    fixture = Path(__file__).parent / 'fixtures/legacy_powder_projects/gsas'
    folder = tmp_path / 'gsas'
    shutil.copytree(fixture, folder)
    source = folder / 'one.exp'
    header = 'HAP1 1PRCF      3    8   0.01000    0NNNNNNNN  '
    last = 'HAP1 1PRCF 2   1.000000E-01   0.000000E+00   1.000000E-02   1.000000E-02'.ljust(80)
    # Terms 9 and 10 of profile 3 are trns and shft, in centidegrees and of the other sign.
    # GSAS moves a line by shft times cos(theta), edi's displacement by cos(2 theta) (ADR-0142).
    shft = -3.0 if displaced else 0.0
    shifts = f'HAP1 1PRCF 3   5.000000E+00{shft:15.6E}'.ljust(80)
    text = _edited(
        source.read_text(encoding='ascii'),
        {
            header: 'HAP1 1PRCF      3   10   0.01000    0NNNNNNNNNN',
            last: f'{last}\n{shifts}',
        },
    )
    source.write_text(text, encoding='ascii')
    if displaced:
        with pytest.raises(edi.IoError, match=r'one\.exp:\d+: a sample displacement \(shft\)'):
            edi.Project.load(source)
        return
    instrument = edi.Project.load(source).experiments[0].instrument
    assert instrument.calib_sample_transparency.value == pytest.approx(-0.05), (
        'trns is in centidegrees and of the other sign'
    )
    assert instrument.calib_sample_displacement.value == 0, 'No displacement is taken over'


# Each file below breaks one rule of the GSAS record format. The wording of the refusals is a pin
# of today's output.
@pytest.mark.parametrize(
    ('changes', 'added', 'message'),
    [
        pytest.param(
            {},
            'INS  1I ITYP    1    1.0\n',
            'I ITYP is a whole-number type and two bounds',
            id='spectrum-without-a-bound',
        ),
        pytest.param(
            {},
            _ITYP,
            'incident spectrum type 1 needs its ICOFF1 record',
            id='spectrum-without-coefficients',
        ),
        pytest.param(
            {},
            _ITYP + 'INS  1ICOFF1   1.0   2.0   3.0\n',
            "ICOFF1 holds 3 values; the incident spectrum's rows hold four",
            id='spectrum-short-row',
        ),
        pytest.param(
            {},
            _ITYP + _COEFFICIENTS,
            'incident spectrum type 1 needs its IECOR1 record',
            id='spectrum-without-correlations',
        ),
        pytest.param(
            {},
            _ITYP + _COEFFICIENTS + 'INS  1IECOR1   0.0\n',
            "IECOR1 field 2 '' is not a number",
            id='spectrum-short-correlations',
        ),
        pytest.param(
            {'FPATH1    95.0': 'FPATH1'}, '', 'FPATH1 states no flight path', id='no-flight-path'
        ),
        pytest.param(
            {'-1.25       7.5': '-1.25'},
            '',
            'a TOF ICONS record is DIFC, DIFA and ZERO',
            id='short-calibration',
        ),
        pytest.param(
            {'-1.25       7.5': '-1.25       7.5       0.5'},
            '',
            'a non-zero DIFB is not read',
            id='reciprocal-term',
        ),
        pytest.param(
            {'INS  1BNKPAR     1.0      91.0\n': ''},
            '',
            'bank 1 has no BNKPAR record',
            id='no-geometry',
        ),
        pytest.param(
            {'1.0      91.0': '1.0'},
            '',
            'a BNKPAR record starts with the flight path',
            id='no-bank-angle',
        ),
        pytest.param(
            {'PRCF      1    7': 'PRCF      2    7'},
            '',
            'TOF profile function 2 is not read (1 and 3 are)',
            id='other-profile',
        ),
        pytest.param(
            {'PRCF      1    7': 'PRCF      3    7'},
            '',
            'profile 3 needs 9 terms',
            id='short-profile',
        ),
        pytest.param(
            {'PRCF      1    7': 'PRCF      1    8', '26   3.5   5': '26   3.5   5   0.2'},
            '',
            'a non-zero term 8 is not read',
            id='extra-term',
        ),
    ],
)
def test_a_tof_bank_refuses_what_its_records_do_not_state(tmp_path, changes, added, message):
    with pytest.raises(native.ERRORS, match=re.escape(message)):
        _load(tmp_path, _edited(_TOF, changes) + added, tof=True)


@pytest.mark.parametrize(
    ('changes', 'message'),
    [
        pytest.param({'IRAD     3': 'IRAD     8'}, 'IRAD 8 names no source', id='other-source'),
        pytest.param({'1.540500': '0.000000'}, 'ICONS states no wavelength', id='no-wavelength'),
        pytest.param(
            {'PRCF      3    8': 'PRCF      4    8'},
            'CW profile function 4 is not read (2 and 3 are)',
            id='other-profile',
        ),
        pytest.param(
            {'PRCF      3    8': 'PRCF      3    5', '2.3   2.8   0.011   0.012': '2.3'},
            'profile 3 needs 8 terms',
            id='short-profile-3',
        ),
        pytest.param(
            {
                'PRCF      3    8': 'PRCF      2    4',
                'INS  1PRCF 2   2.3   2.8   0.011   0.012\n': '',
            },
            'profile 2 needs 5 terms',
            id='short-profile-2',
        ),
        pytest.param(
            {'120   -20   260   0': '120   -20   260   1'},
            'a non-zero GP is not read',
            id='gaussian-size',
        ),
        pytest.param(
            {
                'PRCF      3    8': 'PRCF      3   10',
                '0.011   0.012\n': '0.011   0.012\nINS  1PRCF 3   5.0   -3.0\n',
            },
            'a non-zero trns is not read',
            id='sample-shift',
        ),
        pytest.param({'PXCR': 'PNCR'}, 'a neutron bank has one wavelength', id='neutron-doublet'),
        pytest.param(
            {'0    0.5000': '0    0.0000'},
            'a second wavelength needs its KRATIO',
            id='doublet-without-ratio',
        ),
        pytest.param(
            {'0    0.5000': '1    0.5000'}, 'IPOLA 1. is not read', id='polarization-type'
        ),
    ],
)
def test_a_cw_bank_refuses_what_its_records_do_not_state(tmp_path, changes, message):
    with pytest.raises(native.ERRORS, match=re.escape(message)):
        _load(tmp_path, _edited(_CW, changes), tof=False)
