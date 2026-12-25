# SPDX-License-Identifier: BSD-3-Clause
"""Forms of GSAS `.EXP` records that published projects hold, and that one.exp does not.

The meaning of each record is the GSAS manual's (LAUR 86-748); the expected values are worked out
by hand from it. Space group numbers are those of the International Tables, volume A.
"""

import itertools
import math
import re
import shutil
from pathlib import Path

import edi
import numpy as np
import pytest
from edi.verification import restrict_to_included

_GSAS = Path(__file__).resolve().parents[3] / 'tests/fixtures/legacy_powder_projects/gsas'
_MEASURED = [
    line.split() for line in (_GSAS / 'observed.fxye').read_text(encoding='utf-8').splitlines()[2:]
]


def _load(folder, changes=None, *, drop=(), data=None):
    """Load one.exp with some records replaced or added (by key) and others left out."""
    records = {
        line[:12]: line[12:]
        for line in (_GSAS / 'one.exp').read_text(encoding='utf-8').splitlines()
    }
    records |= changes or {}
    lines = [k + v for k, v in records.items() if not k.startswith(tuple(drop) or ('?',))]
    (folder / 'one.exp').write_text(
        '\n'.join(line.ljust(80) for line in lines) + '\n', encoding='utf-8'
    )
    if data is None:
        shutil.copy(_GSAS / 'observed.fxye', folder)
    else:
        (folder / 'observed.fxye').write_text(data, encoding='utf-8')
    return edi.Project.load(str(folder / 'one.exp'))


def _assert_refused(folder, reason, changes=None, *, drop=(), data=None):
    with pytest.raises(edi.IoError, match=re.escape(reason)):
        _load(folder, changes, drop=drop, data=data)


def _row(values):
    return ''.join(f'{v:15.6E}' for v in values)


_CUBIC = {
    'P m 3': 200, 'P n 3': 201, 'F m 3': 202, 'F d 3': 203, 'I m 3': 204, 'P a 3': 205,
    'I a 3': 206, 'P m 3 m': 221, 'P n 3 n': 222, 'P m 3 n': 223, 'P n 3 m': 224, 'F m 3 m': 225,
    'F m 3 c': 226, 'F d 3 m': 227, 'F d 3 c': 228, 'I m 3 m': 229, 'I a 3 d': 230,
}  # fmt: skip


@pytest.mark.parametrize('old', _CUBIC)
def test_an_old_cubic_symbol_means_the_group_with_the_bar(tmp_path, old):
    group = _load(tmp_path, {'CRS1  SG SYM': f'  {old}'}).structures[0].space_group
    assert group.it_number == _CUBIC[old], (
        'the old symbol means the group with a centre of inversion'
    )
    assert group.name_h_m == old.replace(' 3', ' -3', 1), 'the symbol is written with the bar'
    # GSAS puts the origin on the centre of inversion: choice 2 where a group has two.
    assert group.coord_system_code.startswith('2') == (
        _CUBIC[old] in {201, 203, 222, 224, 227, 228}
    ), 'the origin lies on the centre of inversion, as in GSAS'


@pytest.mark.parametrize('symbol', ['P 2 3', 'P 21 3', 'P 4 3 2', 'F -4 3 m'])
def test_a_cubic_group_without_a_centre_keeps_its_3(tmp_path, symbol):
    assert (
        _load(tmp_path, {'CRS1  SG SYM': f'  {symbol}'}).structures[0].space_group.name_h_m
        == symbol
    ), 'a group without a centre of inversion keeps its symbol'


def _incident(kind, coefficients, esds=(), low=0.0, high=180.0, correlation=0.0):
    """Return the records of an incident spectrum; `correlation` is that of its first two terms."""
    p = [*coefficients, *[0.0] * 12][:12]
    s = [*esds, *[0.0] * 12][:12]
    pairs = [(i, j) for i in range(12) for j in range(i, 12)]
    c = [1.0 if i == j else correlation if (i, j) == (0, 1) else 0.0 for i, j in pairs]
    records = {'HST  1I ITYP': f'{kind:5d}{low:10.4f}{high:10.4f}         1'}
    for r in range(3):
        records[f'HST  1ICOFF{r + 1}'] = _row(p[4 * r : 4 * r + 4])
        records[f'HST  1IECOF{r + 1}'] = _row(s[4 * r : 4 * r + 4])
    for r in range(8):
        records[f'HST  1IECOR{r + 1}'] = ''.join(f'{v:6.3f}' for v in c[10 * r : 10 * r + 10])
    return records


# The incident intensity at T = 20 (the last point, 20 degrees), by the manual's formulas:
# X = 2/20 - 1 = -0.9 has T1 = -0.9, T2 = 2(0.81) - 1 = 0.62; X = 20/10 = 2 has T1 = 2, T2 = 7.
_SPECTRA = {
    'exponentials': (1, [2, 3, 0.05, 4, 0.0025], 2 + 3 / math.e + 4 / math.e),
    'Maxwell and exponentials': (
        2, [2, 3.2e6, 400, 4, 0.0025, 8, 0.000125], 2 + 1 / math.e + 4 / math.e + 8 / math.e),
    'Chebyshev in 2/T - 1': (3, [5, 2, 3], 5 - 1.8 + 1.86),
    'Maxwell and Chebyshev': (4, [5, 3.2e6, 400, 2, 3], 5 + 1 / math.e - 1.8 + 1.86),
    'Chebyshev in T/10': (5, [5, 2, 3], 5 + 4 + 21),
}  # fmt: skip


@pytest.mark.parametrize('name', _SPECTRA)
def test_the_counts_are_divided_by_the_incident_spectrum(tmp_path, name):
    kind, coefficients, expected = _SPECTRA[name]
    data = _load(tmp_path, _incident(kind, coefficients)).experiments[0].data
    _, y, sigma = map(float, _MEASURED[-1])
    assert data.intensity_meas[-1] == pytest.approx(y / expected, rel=1e-6), (
        'the counts are divided by the incident intensity'
    )
    assert data.intensity_meas_su[-1] == pytest.approx(sigma / expected, rel=1e-6), (
        'the uncertainty is divided by the incident intensity'
    )


def test_the_incident_uncertainty_enters_each_points(tmp_path):
    # I = 5 + 2 * 2 = 9 at 20 degrees, its variance 0.3^2 + (2 * 0.2)^2 + 2(-0.5)(0.3)(2 * 0.2).
    records = _incident(5, [5, 2], [0.3, 0.2], correlation=-0.5)
    data = _load(tmp_path, records).experiments[0].data
    _, y, sigma = map(float, _MEASURED[-1])
    expected = math.sqrt(sigma**2 + (y / 9) ** 2 * (0.09 + 0.16 - 0.12)) / 9
    assert data.intensity_meas_su[-1] == pytest.approx(expected, rel=1e-6), (
        'the uncertainty of the incident spectrum adds to that of the counts'
    )


def test_no_point_stays_outside_the_incident_spectrum(tmp_path):
    project = _load(tmp_path, _incident(3, [5], low=18.6, high=19.8))
    inside = [float(x) / 100 for x, *_ in _MEASURED if 18.6 <= float(x) / 100 <= 19.8]
    assert list(project.experiments[0].data.two_theta) == pytest.approx(inside), (
        'only points inside the range of the incident spectrum stay'
    )


def test_a_measured_incident_spectrum_is_refused_by_name(tmp_path):
    _assert_refused(tmp_path, 'measured point by point', _incident(10, []))


def test_a_second_wavelength_without_a_ratio_has_one_half(tmp_path):
    # gsasnews.txt, 1994: 0.5 "is the value GSAS will assume".
    icons = '  1.540500  1.544300       0.0         0       0.5    0'
    instrument = _load(tmp_path, {'HST  1 ICONS': icons}).experiments[0].instrument
    assert instrument.setup_wavelength_2.value == 1.5443, (
        'the second wavelength is that of the project'
    )
    assert instrument.setup_wavelength_2_to_1_ratio.value == 0.5, (
        'a second wavelength without a ratio has the ratio GSAS assumes'
    )


def _gaussian(asym=0.0, flags='YYYNNN'):
    return {
        'HAP1 1PRCF  ': f'    1    6      0.01     {flags}',
        'HAP1 1PRCF 1': _row([200, -400, 500, asym]),
        'HAP1 1PRCF 2': _row([0, 0]),
    }


def test_cw_profile_function_1_is_a_gaussian(tmp_path):
    peak = _load(tmp_path, _gaussian()).experiments[0].instrument_profile
    # sigma^2 in centidegrees^2 to FWHM^2 in degrees^2.
    factor = 8 * math.log(2) / 1e4
    assert peak.broad_gauss_u.value == pytest.approx(200 * factor), (
        'U is the Gaussian width of the project as a full width at half maximum'
    )
    assert peak.broad_gauss_v.value == pytest.approx(-400 * factor), (
        'V is the Gaussian width of the project as a full width at half maximum'
    )
    assert peak.broad_gauss_w.value == pytest.approx(500 * factor), (
        'W is the Gaussian width of the project as a full width at half maximum'
    )
    assert peak.broad_lorentz_x.value == peak.broad_lorentz_y.value == 0, (
        'a Gaussian profile has no Lorentzian width'
    )
    assert peak.broad_gauss_u.free, 'a width that GSAS fits is free'
    assert not peak.broad_lorentz_x.free, 'a width the profile does not have is not free'


@pytest.mark.parametrize('terms', [{'asym': 35.5}, {'flags': 'YYYYNN'}])
def test_the_asymmetry_of_cw_profile_function_1_is_refused_by_name(tmp_path, terms):
    _assert_refused(tmp_path, 'asym of CW profile function 1 is not read', _gaussian(**terms))


def test_a_histogram_before_powpref_has_the_range_of_its_points(tmp_path):
    changes = {' EXPR  HTYP1': '  PXCR', 'HST  1EXC  1': '     0.000    18.300'}
    project = _load(tmp_path, changes, drop=['HST  1 TRNGE'])
    fitted = [float(x) / 100 for x, *_ in _MEASURED if float(x) / 100 > 18.3]
    experiment = project.experiments[0]
    assert experiment.background_x_min == pytest.approx(fitted[0]), (
        'the background starts at the first fitted point'
    )
    assert experiment.background_x_max == pytest.approx(20), (
        'the background ends at the last fitted point'
    )


_TOF = {
    ' EXPR  HTYP1': '  PNT',
    'HST  1BNKPAR': '    1.0000     90.00',
    'HST  1 TRNGE': '   5.05000   5.35000',
    'HAP1 1PRCF  ': '    1   12   0.01000',
    'HAP1 1PRCF 1': _row([0, 0.14, 0.055, 0.0034]),
    'HAP1 1PRCF 2': _row([0, 90, 0, 0]),
    'HAP1 1PRCF 3': _row([0, 0, 0, 0]),
}
_TOF_DATA = 'TOF\nBANK 1 5 5 CONST 5000 100 0 0 FXYE\n' + ''.join(
    f'{5000 + 100 * i} 100 10\n' for i in range(5)
)


def test_a_tof_histogram_has_three_calibration_constants(tmp_path):
    # Columns 41 to 50 are a constant wavelength record's polarization.
    icons = '   4368.97      0.02      2.11         0   0.50000'
    project = _load(tmp_path, _TOF | {'HST  1 ICONS': icons}, data=_TOF_DATA)
    instrument = project.experiments[0].instrument
    assert instrument.calib_d_to_tof_linear.value == 4368.97, 'DIFC is the linear constant'
    assert instrument.calib_d_to_tof_quadratic.value == 0.02, 'DIFA is the quadratic constant'
    assert instrument.calib_d_to_tof_offset.value == 2.11, 'ZERO is the offset'


def test_the_tof_of_an_incident_spectrum_is_in_milliseconds(tmp_path):
    icons = '   4368.97      0.02      2.11         0'
    plain = _load(tmp_path, _TOF | {'HST  1 ICONS': icons}, data=_TOF_DATA)
    before = plain.experiments[0].data.intensity_meas[0]
    records = _TOF | {'HST  1 ICONS': icons} | _incident(5, [5, 2])
    after = _load(tmp_path, records, data=_TOF_DATA).experiments[0].data.intensity_meas[0]
    assert after == pytest.approx(before / (5 + 2 * 5.05 / 10)), (
        'the incident spectrum is a function of the time in milliseconds'
    )
    # T = 5.05 ms, the middle of the first bin


_TIE = {'LNCN   1   1': '  1  2X     1.00001  3X     1.0000'}


@pytest.mark.parametrize(('fixed', 'atom'), [((3,), 'P3'), ((2, 3), 'CA2')])
def test_a_constraint_on_a_fixed_value_is_refused_by_name(tmp_path, fixed, atom):
    changes = {f'CRS1  AT  {n}B': '  0.010000'.ljust(62) + 'I' for n in fixed}
    reason = f'ties X of atom {atom}, which GSAS does not refine (LNCN 1)'
    _assert_refused(tmp_path, reason, changes | _TIE)


@pytest.mark.parametrize('function', [2, 4, 5, 6])
def test_a_constant_background_is_read_from_any_function(tmp_path, capfd, function):
    changes = {'HST  1BAKGD ': f'{function:5d}    3    N    0    N', 'HST  1BAKGD1': _row([12.5])}
    experiment = _load(tmp_path, changes).experiments[0]
    assert experiment.background_type == 'chebyshev', 'the background is a Chebyshev series'
    assert [t.coef.value for t in experiment.background_terms] == [12.5, 0, 0], (
        'the constant is the first term and the others are zero'
    )
    assert f"GSAS's function {function}" in capfd.readouterr().err, (
        'the note names the function of the project'
    )


@pytest.mark.parametrize('function', [2, 4, 5, 6])
def test_another_background_of_these_functions_is_refused(tmp_path, function):
    head = f'{function:5d}    3    N    0    N'
    changes = {'HST  1BAKGD ': head, 'HST  1BAKGD1': _row([12.5, 0, 1])}
    _assert_refused(tmp_path, f'background function {function}', changes)


def test_a_blank_absorption_is_none(tmp_path):
    assert _load(tmp_path, {'HST  1ABSCOR': ' ' * 18 + '0.000000E+00'}).experiments, (
        'a blank absorption record stops nothing'
    )


def test_a_project_with_nothing_to_calculate_says_so(tmp_path):
    _assert_refused(tmp_path, 'the project has no histogram', drop=[' EXPR  NHST', ' EXPR  HTYP'])
    _assert_refused(tmp_path, 'phase 1 holds no atoms', {'CRS1   NATOM': '    0'})


def test_a_table_of_peak_shapes_is_refused_by_name(tmp_path):
    icons = '   4368.97      0.02      2.11         0'
    changes = _TOF | {'HST  1 ICONS': icons, 'HAP1 1PRCF  ': '   -3   12   0.01000'}
    _assert_refused(tmp_path, 'table of peak shifts and shapes (-3)', changes, data=_TOF_DATA)


def _displaced(shft=0.0, flag='N', trns=0.0):
    return {
        'HAP1 1PRCF  ': f'    2    8      0.01     NNNNNNN{flag}',
        'HAP1 1PRCF 1': _row([2, -2, 5, 1]),
        'HAP1 1PRCF 2': _row([1, trns, 0, shft]),
    }


def test_the_transparency_moves_a_line_by_sin_two_theta(tmp_path):
    # GSAS subtracts Ts sin(2 theta), in centidegrees, from the position.
    instrument = _load(tmp_path, _displaced(trns=3.0)).experiments[0].instrument
    assert instrument.calib_sample_transparency.value == pytest.approx(-0.03), (
        'the transparency has the size of the GSAS term and the other sign'
    )


@pytest.mark.parametrize(
    ('terms', 'reason'),
    [
        ({'shft': 4.9}, 'a sample displacement (shft) moves a line by cos θ'),
        ({'flag': 'Y'}, 'profile term 8 (shft)'),
    ],
)
def test_a_displacement_by_cos_theta_is_refused_by_name(tmp_path, terms, reason):
    # GSAS moves a line by cos(theta), the FullProf term edi has by cos(2 theta).
    _assert_refused(tmp_path, reason, _displaced(**terms))


# Mantid's logarithmic bins from 5000 with the ratio 1.02, by their centres.
_CENTRES = [5050 * 1.02**i for i in range(5)]
_MANTID = '# File generated by Mantid\nBANK 1 5 5 SLOG 5000 5520 0.0200000 0 FXYE\n' + ''.join(
    f'{x:.6f} 100 10\n' for x in _CENTRES
)


@pytest.mark.parametrize('late', [False, True])
def test_a_calibration_of_points_half_a_bin_late_is_refused(tmp_path, late):
    # GSAS puts a point halfway to the next x of the file; TRNGE holds the first and last it used.
    x = [(a + b) / 2 for a, b in itertools.pairwise(_CENTRES)] if late else _CENTRES
    changes = _TOF | {
        'HST  1 ICONS': '   4368.97      0.02      2.11         0',
        'HST  1 TRNGE': f'{x[0] / 1000:10.5f}{x[-1] / 1000:10.5f}',
    }
    if late:
        _assert_refused(tmp_path, 'half a bin later', changes, data=_MANTID)
    else:
        times = _load(tmp_path, changes, data=_MANTID).experiments[0].data.time_of_flight
        assert list(times) == pytest.approx(x, rel=1e-6), 'the points are those of the file'


# Eight points from 18.25 to 20 degrees as ESD records, pairs of counts and uncertainties in 8
# columns each. The third point has counts far above the others and the uncertainty 0.
_COUNTS = [(121, 3.5), (90, 6), (5000, 0), (110, 5), (144, 9), (100, 4), (101, 2), (85, 7)]
_ANGLES = [18.25 + 0.25 * i for i in range(8)]


def _esd_data():
    pairs = [f'{y:8.1f}{sigma:8.2f}' for y, sigma in _COUNTS]
    rows = [''.join(pairs[:5]), ''.join(pairs[5:])]
    return '\n'.join(['Counts', 'BANK 1 8 2 CONST 1825 25 0 0 ESD', *rows]) + '\n'


@pytest.mark.parametrize('name', _SPECTRA)
def test_a_point_without_an_uncertainty_is_not_measured(tmp_path, name):
    # GSAS leaves out a point whose uncertainty is 0. That of the incident spectrum, which every
    # corrected point gets, makes no measured point of it.
    kind, coefficients, _ = _SPECTRA[name]
    records = _incident(kind, coefficients, [0.3, 0.2])
    project = _load(tmp_path, records, data=_esd_data())
    experiment = project.experiments[0]
    axis = np.asarray(experiment.data.axis())
    dead = axis[2]
    assert axis == pytest.approx(_ANGLES), 'every point of the file is listed'
    assert experiment.data.intensity_meas[2] > 0, 'the point keeps its counts'
    assert [i for i, s in enumerate(experiment.data.intensity_meas_su) if s == 0] == [2], (
        'the point keeps the uncertainty 0, and every other point has one'
    )
    assert tuple(experiment.unmeasured_regions) == ((dead, dead),), (
        'the point is listed as not measured'
    )
    assert list(restrict_to_included(experiment, axis)) == [x for x in axis if x != dead], (
        'a fit takes every other point'
    )
    project.calculate()
    calculated = np.asarray(experiment.data.intensity_calc)
    assert list(axis[~np.isfinite(calculated)]) == [dead], (
        'only the point that was not measured has no calculated intensity'
    )
    assert [i for i, s in enumerate(experiment.data.calc_status) if s == 'excl'] == [2], (
        'the project marks that point alone as left out'
    )
    project.save_as(tmp_path / 'saved')
    reopened = edi.Project.load(tmp_path / 'saved').experiments[0]
    assert tuple(reopened.unmeasured_regions) == ((dead, dead),), (
        'the point stays not measured when the project is saved and opened again'
    )
