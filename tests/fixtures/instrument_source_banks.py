"""Independent native controls for instrument file bank selection and replacement."""

from __future__ import annotations

import re
from dataclasses import dataclass, field, replace
from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

from tests.fixtures import instrument_cif_source as native
from tests.fixtures.maud_asymmetry import reference as maud
from tests.fixtures.project_save.reference import six_digits

FIXTURES = Path(__file__).resolve().parent
FULLPROF = FIXTURES / 'instrument_resolution/fullprof'
THERMAL = '_instrument.calib_d_to_tof_thermal_offset'
DISPLACEMENT = '_instrument.calib_sample_displacement'
TRANSPARENCY = '_instrument.calib_sample_transparency'
POLARIZATION = '_instrument.setup_polarization_coefficient'
MONOCHROMATOR = '_instrument.setup_monochromator_twotheta'
BANK_ANGLE = '_instrument.setup_twotheta_bank'
FCJ = ('_instrument_profile.asym_fcj_sl', '_instrument_profile.asym_fcj_dl')
# Legacy GSAS CW records give variances and centidegree widths.
GSAS_CW_WIDTH_CONVERSIONS = (
    '_instrument_profile.broad_gauss_u',
    '_instrument_profile.broad_gauss_v',
    native.WIDTH,
    '_instrument_profile.broad_lorentz_x',
    '_instrument_profile.broad_lorentz_y',
)
TYPE = '_peak_profile.function'
PROBE = '_experiment_type.radiation_probe'
GAUSS = '_instrument_profile.broad_gauss_law'
LORENTZ = '_instrument_profile.broad_lorentz_law'
RECIPROCAL = '_instrument.calib_d_to_tof_reciprocal'
CW_OFFSETS = {native.CW_ZERO: 0.125, DISPLACEMENT: 0.08, TRANSPARENCY: 0.06}
TOF_OFFSETS = {native.TOF_ZERO: 13.5, THERMAL: 6.75}
OFFSET_TAGS = {*CW_OFFSETS, *TOF_OFFSETS}
SETUP = {POLARIZATION: 0.42, MONOCHROMATOR: 6}
NUMERIC = re.compile(r'^([-+]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][-+]?\d+)?)(?:\([^)]*\))?$')
# Direct MAUD/FCJ quadrature on the three grids gives attainable RMS of
# 0.10715, 0.07890 and 0.10539. Leave at least two percentage points for
# the converter's finite grid and native aperture precision.
MAUD_RMS_LIMITS = {(24, 88, 0.04): 0.13, (36, 84, 0.02): 0.10, (10, 150, 0.02): 0.13}


@dataclass(frozen=True)
class Case:
    name: str
    suffix: str
    format: str
    text: str
    expected: dict
    bank: str = ''
    banks: tuple = ('',)
    knots: dict = field(default_factory=dict)
    diagnostic: str = ''
    receiver: dict = field(default_factory=dict)
    grid: tuple = ()
    converted: tuple[str, ...] = ()

    @property
    def tof(self):
        return self.expected['_experiment_type.beam_mode'] == 'time-of-flight'

    @property
    def expected_bank(self):
        if self.bank or len(self.banks) != 1:
            return self.bank
        return self.banks[0]


def named_block(name, body):
    return body.replace('data_bank\n', f'data_{name}\n', 1)


def cif_case(name, fields, *, text=None, knots=None, banks=('bank',), **options):
    knots = knots or {}
    return Case(
        name,
        '.cif',
        'cif',
        native.cif_text(fields, knots) if text is None else text,
        fields,
        knots=knots,
        banks=banks,
        **options,
    )


def cif_cases():
    # A complete source may omit only receiver-side offsets; a CIF null also states no value.
    for name, value in (('omitted', None), ('null', '?'), ('declared', -2.25)):
        fields = native.CROSSOVER | {native.TOF_ZERO: -3.125}
        if value is not None:
            fields[THERMAL] = value
        yield cif_case(f'cif-crossover-thermal-{name}', fields)
    yield cif_case('cif-cw-displacement', native.CW_LAW | {DISPLACEMENT: 0.19, TRANSPARENCY: '?'})
    yield cif_case('cif-cw-transparency', native.CW_LAW | {TRANSPARENCY: -0.07, DISPLACEMENT: '.'})
    for source_tag, receiver_tag, name in (
        (DISPLACEMENT, TRANSPARENCY, 'displacement'),
        (TRANSPARENCY, DISPLACEMENT, 'transparency'),
    ):
        yield cif_case(
            f'cif-cw-composed-overflow-{name}',
            native.CW_LAW | {source_tag: '1e308'},
            receiver={source_tag: 0, receiver_tag: '1e308'},
            diagnostic=r'(?i)displacement|transparency|line shift',
        )
    cw = native.cif_text(native.CW_LAW, {})
    yield cif_case(
        'cif-single-declared-bank-explicit',
        native.CW_LAW,
        text=named_block('standard_7', cw),
        bank='standard_7',
        banks=('standard_7',),
    )
    for name, text_value in (
        ('comment', '# _riet_par_caglioti_value appears only in a comment\n'),
        ('quoted', '_metadata.description "literal _riet_par_caglioti_value"\n'),
        ('semicolon', '_metadata.description\n;\ndata_impostor\n_riet_par_caglioti_value\n;\n'),
        ('schema-text', '_metadata.description "literal _edi.schema_version"\n'),
    ):
        framed = cw
        if name == 'schema-text':
            framed = framed.replace('_edi.schema_version 6\n', '')
        framed = framed.replace('data_bank\n', 'data_bank\n' + text_value, 1)
        yield cif_case(f'cif-framing-{name}', native.CW_LAW, text=framed)

    first = named_block(
        'first', cw.replace(f'{native.WAVELENGTH} 1.01', f'{native.WAVELENGTH} 0.97')
    )
    second = named_block('second', cw)
    choices = ('first', 'second')
    yield cif_case(
        'cif-bank-ambiguous',
        native.CW_LAW,
        text=first + second,
        banks=choices,
        diagnostic=r'(?i)bank|select',
    )
    yield cif_case(
        'cif-bank-unknown',
        native.CW_LAW,
        text=first + second,
        bank='absent',
        banks=choices,
        diagnostic=r'(?i)bank|absent',
    )
    invalid = first.replace(f'{native.WIDTH} 0.028', f'{native.WIDTH} invalid')
    yield cif_case(
        'cif-valid-sibling-after-invalid-number',
        native.CW_LAW,
        text=invalid + second,
        bank='second',
        banks=choices,
    )
    yield cif_case(
        'cif-select-invalid-number',
        native.CW_LAW,
        text=invalid + second,
        bank='first',
        banks=choices,
        diagnostic=r'(?i)invalid|number|broad_gauss_w',
    )
    invalid_pdcif = named_block('first', native.cif_text(native.TOF_LAW, {}))
    invalid_pdcif += 'loop_\n_pd_calib_d_to_tof.power\n_pd_calib_d_to_tof.coeff\n3 7\n'
    yield cif_case(
        'cif-valid-sibling-after-invalid-calibration',
        native.CW_LAW,
        text=invalid_pdcif + second,
        bank='second',
        banks=choices,
    )
    text_second = second.replace(
        'data_second\n', 'data_second\n_metadata.description\n;\ndata_fake\n;\n'
    )
    yield cif_case(
        'cif-bank-ignores-text-header',
        native.CW_LAW,
        text=first + text_second,
        bank='second',
        banks=choices,
    )

    for geometry, fields, knots in (
        ('cw', native.CW_TABLE, native.CW_KNOTS),
        ('tof', native.TOF_TABLE, native.TOF_KNOTS),
    ):
        yield cif_case(f'cif-{geometry}-table-without-id', fields, knots=knots)
        yield cif_case(f'cif-{geometry}-table-with-id', fields, knots={'id': (1, 2), **knots})
        table = native.cif_text(fields, knots)
        for tag, tail in (
            ('auxiliary-id', 'loop_\n_instrument_profile_table.id\n1\n'),
            (
                'wrong-axis',
                'loop_\n_instrument_profile_table.'
                + ('two_theta' if geometry == 'tof' else 'd_spacing')
                + '\n1\n',
            ),
        ):
            yield cif_case(
                f'cif-{geometry}-table-{tag}',
                fields,
                text=table + tail,
                diagnostic=r'(?i)table|loop|axis|duplicate',
            )
        yield cif_case(
            f'cif-{geometry}-table-extra-column',
            fields,
            text=native.cif_text(fields, {**knots, 'invalid_column': (7, 9)}),
            diagnostic=r'(?i)table|column|invalid_column',
        )


def numbers(text, keyword):
    line = next(line for line in text.splitlines() if line.startswith(keyword + ' '))
    return tuple(map(float, line.split()[1:]))


def fullprof_cases():
    cw = (
        'Standalone CW instrument, Res=1\nJOBT XRAY\nWAVE 1.01 1.043 0.32\n'
        'PROF 7 0 0 0\n0.012 0.001 0.028 0.020 0.014 0.031\n'
        'ASYM 0.021 0.037\nCTHM 0.25\n'
    )
    # FullProf Res=1 uses native angular widths; its CTHM is cos²(2θ_m).
    cw_expected = native.CW_LAW | {
        TYPE: 'cwl_tch_pseudo_voigt_fcj',
        '_instrument_profile.broad_gauss_v': 0.001,
        FCJ[0]: 0.021,
        FCJ[1]: 0.037,
        POLARIZATION: 0.5,
        MONOCHROMATOR: 60,
    }
    cw_expected.pop(native.CW_ZERO)
    yield Case('irf-cw-preserves-receiver-shifts', '.irf', 'fullprof-irf', cw, cw_expected)
    yield Case(
        'irf-cw-invalid-job',
        '.irf',
        'fullprof-irf',
        cw.replace('JOBT XRAY', 'JOBT XRAY NEUT'),
        cw_expected,
        diagnostic=r'(?i)JOBT|neutron|x-rays',
    )

    yield from fullprof_tof_cases()


def fullprof_tof_cases():
    raw = (FULLPROF / 'res6-file/jason_gppd.irf').read_text()
    (dtt,) = numbers(raw, 'D2TOF')[:1]
    dtt_t, inverse, x_cross, width = numbers(raw, 'D2TOT')
    rates = (*numbers(raw, 'ALFBE'), *numbers(raw, 'ALFBT'))
    ordered_rates = tuple(
        f'_instrument_profile.{kind}_time_{branch}_{order}'
        for branch in ('epithermal', 'thermal')
        for order in range(2)
        for kind in ('rise', 'decay')
    )
    widths = dict(
        zip(
            native.TOF_WIDTHS,
            (*reversed(numbers(raw, 'SIGMA')), *reversed(numbers(raw, 'GAMMA'))),
            strict=True,
        )
    )
    expected = native.CROSSOVER | widths | dict(zip(ordered_rates, rates, strict=True))
    expected |= {
        native.DIFC: dtt,
        BANK_ANGLE: numbers(raw, 'TWOTH')[0],
        '_instrument.calib_d_to_tof_thermal_linear': dtt_t,
        '_instrument.calib_d_to_tof_thermal_reciprocal': inverse,
        '_instrument.calib_crossover_position': x_cross,
        '_instrument.calib_crossover_width': width,
    }
    # D2TOF and D2TOT contain the calibration coefficients, but neither states
    # a standalone zero. Both offset values and free flags come from the receiver.
    for offset in TOF_OFFSETS:
        expected.pop(offset, None)
    yield Case('irf-crossover-keeps-both-zeros', '.irf', 'fullprof-irf', raw, expected)
    first = raw[raw.index('TOFRG') :]
    second = first.replace('7478.332', '7541.25').replace('32.000', '37.500')
    multi = 'NPROF 10\n' + first + 'NPROF 10\n' + second
    chosen = expected | {native.DIFC: 7541.25, '_instrument_profile.broad_gauss_sigma_1': 37.5}
    yield Case('irf-crossover-bank-2', '.irf', 'fullprof-irf', multi, chosen, '2', ('1', '2'))
    yield Case(
        'irf-ambiguous-bank',
        '.irf',
        'fullprof-irf',
        multi,
        chosen,
        banks=('1', '2'),
        diagnostic=r'(?i)bank|select',
    )

    bad_first = first.replace('D2TOT ', 'BAD_DIRECTIVE ')
    yield Case(
        'irf-valid-sibling-after-invalid-bank',
        '.irf',
        'fullprof-irf',
        'NPROF 10\n' + bad_first + 'NPROF 10\n' + second,
        chosen,
        '2',
        ('1', '2'),
    )


def gsas_expected(text, bank):
    def record(label):
        prefix = f'INS{bank:3}{label}'
        raw = next(line for line in text.splitlines() if line.startswith(prefix))
        return list(map(float, raw[len(prefix) :].split()))

    linear, quadratic, zero = record(' ICONS')
    _, angle, *_ = record('BNKPAR')
    profile = record('PRCF 1') + record('PRCF 2') + record('PRCF 3')
    terms = dict(zip(native.TOF_WIDTHS, profile[3:9], strict=True))
    alpha, beta0, beta1 = profile[:3]
    return (
        native.TOF_LAW
        | terms
        | {
            native.DIFC: linear,
            native.QUADRATIC: quadratic,
            native.TOF_ZERO: zero,
            BANK_ANGLE: angle,
            RECIPROCAL: 0,
            '_instrument_profile.rise_alpha_0': 0,
            '_instrument_profile.rise_alpha_1': alpha,
            '_instrument_profile.decay_beta_0': beta0,
            '_instrument_profile.decay_beta_1': beta1,
        }
    )


def gsas_cases():
    # The archived HRPD records follow the GSAS manual's ICONS and PRCF3 order.
    text = (FIXTURES / 'instrument_resolution/isishrpd.prm').read_text()
    choices = ('1', '2', '3')
    for ending, bank in (('.prm', 1), ('.iparm', 2)):
        valid = gsas_expected(text, bank)
        yield Case(
            f'gsas{ending}-bank-{bank}', ending, 'gsas-prm', text, valid, str(bank), choices
        )
        yield Case(
            f'gsas{ending}-ambiguous',
            ending,
            'gsas-prm',
            text,
            valid,
            banks=choices,
            diagnostic=r'(?i)bank|select',
        )
        corrupted = re.sub(rf'(?m)^(INS  {bank}PRCF\s+)3', r'\g<1>8', text, count=1)
        yield Case(
            f'gsas{ending}-invalid-bank',
            ending,
            'gsas-prm',
            corrupted,
            valid,
            str(bank),
            diagnostic=r'(?i)profile function|bank|profile 8',
        )

        other_bank = 2 if bank == 1 else 1
        yield Case(
            f'gsas{ending}-valid-sibling-after-invalid-bank',
            ending,
            'gsas-prm',
            corrupted,
            gsas_expected(text, other_bank),
            str(other_bank),
            choices,
        )

    raw = {
        'Type': 'PNC',
        'Lam': 1.023,
        'Zero': -0.083,
        'U': 345,
        'V': 18,
        'W': 211,
        'X': 2.9,
        'Y': 3.1,
        'Z': 1.9,
        'SH/L': 0.074,
    }
    other = raw | {'Lam': 1.071, 'W': 291, 'Zero': 0.21, 'SH/L': 0.052}

    def block(entries):
        return ''.join(f'{key}:{value}\n' for key, value in entries.items())

    text = '#GSAS-II instrument\n#Bank 1:\n' + block(other) + '#Bank 2:\n' + block(raw)
    gaussian_variance_to_fwhm_squared = 8 * np.log(2) / 10_000
    valid = native.CW_LAW | {
        TYPE: 'cwl_tch_pseudo_voigt_fcj',
        PROBE: 'neutron',
        native.WAVELENGTH: raw['Lam'],
        native.CW_ZERO: raw['Zero'],
        native.RATIO: 0,
        '_instrument_profile.broad_gauss_u': raw['U'] * gaussian_variance_to_fwhm_squared,
        '_instrument_profile.broad_gauss_v': raw['V'] * gaussian_variance_to_fwhm_squared,
        native.WIDTH: raw['W'] * gaussian_variance_to_fwhm_squared,
        '_instrument_profile.broad_lorentz_x': raw['Y'] / 100,
        '_instrument_profile.broad_lorentz_y': raw['X'] / 100,
        '_instrument_profile.broad_lorentz_z': raw['Z'] / 100,
        FCJ[0]: raw['SH/L'] / 2,
        FCJ[1]: raw['SH/L'] / 2,
    }
    for key in (POLARIZATION, MONOCHROMATOR, native.SECOND, native.RATIO):
        valid.pop(key)
    # GSAS-II also gives the sum of the aperture terms.
    converted = (*GSAS_CW_WIDTH_CONVERSIONS, '_instrument_profile.broad_lorentz_z', *FCJ)
    yield Case(
        'instprm-bank-2',
        '.instprm',
        'gsas-ii-instprm',
        text,
        valid,
        '2',
        ('1', '2'),
        converted=converted,
    )
    absent_zero = {tag: value for tag, value in valid.items() if tag != native.CW_ZERO}
    yield Case(
        'instprm-omitted-zero',
        '.instprm',
        'gsas-ii-instprm',
        text.replace('Zero:-0.083\n', ''),
        absent_zero,
        '2',
        ('1', '2'),
        converted=converted,
    )
    yield Case(
        'instprm-ambiguous',
        '.instprm',
        'gsas-ii-instprm',
        text,
        valid,
        banks=('1', '2'),
        diagnostic=r'(?i)bank|select',
    )
    yield Case(
        'instprm-invalid-bank',
        '.instprm',
        'gsas-ii-instprm',
        text.replace('SH/L:0.074', 'SH/L:-0.074'),
        valid,
        '2',
        diagnostic=r'(?i)SH/L|negative',
    )

    yield Case(
        'instprm-valid-sibling-after-invalid-bank',
        '.instprm',
        'gsas-ii-instprm',
        text.replace('SH/L:0.052', 'SH/L:-0.052'),
        valid,
        '2',
        ('1', '2'),
        converted=converted,
    )


def maud_device(name, *, wavelength, active, offset=None):
    raw = (FIXTURES / 'maud_asymmetry/shared.par').read_text()
    body = ''.join(
        line + '\n'
        for line in raw.splitlines()
        if not line.startswith(('data_', '_pd_proc_2theta_range_'))
    )
    body = body.replace('_device shared', f'_device {name}').replace('1.5405981', str(wavelength))
    # Keep η inside [0, 1] over every possible 2θ when composing the sample width.
    body = body.replace('0.012\n', '0.005\n')
    if not active:
        body = body.replace('72.17134\n-.229337\n', '0\n')
    if offset is not None:
        body += f'_riet_par_2-theta_offset {offset}\n'
    return body


def maud_expected(wavelength, *, active, offset=None):
    # The source records W, V, U and η₀, η₁. MAUD displacement adds to the measured
    # axis, so the offset applied to the calculated peak position has the opposite sign.
    values = {tag: native.CW_SETUP[tag] for tag in ('_experiment_type.beam_mode', PROBE)}
    values |= {
        TYPE: 'cwl_pseudo_voigt_fcj' if active else 'cwl_pseudo_voigt',
        native.WAVELENGTH: wavelength,
        native.RATIO: 0,
        POLARIZATION: 0.5,
        GAUSS: 'tan_theta',
        native.WIDTH: 0.00252935,
        '_instrument_profile.broad_gauss_v': 0.002716717,
        '_instrument_profile.broad_gauss_u': 0.002312246,
        '_peak_profile.mixing_eta_0': 0,
        '_peak_profile.mixing_eta_1': 0.005,
    }
    if offset is not None:
        values[native.CW_ZERO] = -offset
    return values


def measured_scan(low, high, step):
    points = np.linspace(low, high, round((high - low) / step) + 1)
    return 'loop_\n_pd_meas_position\n_pd_meas_intensity_total\n' + ''.join(
        f'{point:.5f} 10\n' for point in points
    )


def maud_cases():
    choices = ('1', '2')
    for ending, offset in (('.par', 0.19), ('.mdb', None), ('.cif', -0.21)):
        first = 'data_first\n' + maud_device('first', wavelength=0.98, active=False)
        second = 'data_second\n' + maud_device(
            'second', wavelength=1.054, active=False, offset=offset
        )
        expected = maud_expected(1.054, active=False, offset=offset)
        yield Case(f'maud{ending}-bank-2', ending, 'maud', first + second, expected, '2', choices)
        yield Case(
            f'maud{ending}-ambiguous',
            ending,
            'maud',
            first + second,
            expected,
            banks=choices,
            diagnostic=r'(?i)bank|select',
        )
        bad = second.replace("'Caglioti PV'", "'Unsupported model'")
        yield Case(
            f'maud{ending}-invalid-device',
            ending,
            'maud',
            first + bad,
            expected,
            '2',
            diagnostic=r'(?i)broadening|caglioti|unsupported',
        )
        yield Case(
            f'maud{ending}-valid-sibling-after-invalid-bank',
            ending,
            'maud',
            first + bad,
            maud_expected(0.98, active=False),
            '1',
            choices,
        )
    first = maud_device('first', wavelength=1.01, active=True)
    second = maud_device('second', wavelength=1.054, active=True)
    scan = measured_scan(24, 88, 0.04)
    joined = first.replace(
        '_diffrn_measurement_device first\n',
        '_diffrn_measurement_device first _diffrn_measurement_device second\n',
    )
    for where, content in (
        ('before', scan + first + second),
        ('between', first + scan + second),
        ('after', first + second + scan),
        ('same-line', scan + joined),
    ):
        for index in (1, 2):
            yield Case(
                f'maud-shared-scan-{where}-bank-{index}',
                '.par',
                'maud',
                'data_shared\n' + content,
                maud_expected(1.054, active=True),
                str(index),
                choices,
                diagnostic=(
                    r'(?i)(?:shar|ambigu|multiple).*(?:data set|scan|pattern)|'
                    r'(?:data set|scan|pattern).*(?:shar|ambigu|multiple)'
                ),
            )

    def dataset(title, body):
        return f'#subordinateObject_{title}\n{body}#end_subordinateObject_{title}\n'

    distinct = (
        'data_distinct\n'
        + dataset('Data set first', first + scan)
        + dataset('Data set second', measured_scan(36, 84, 0.02) + second)
    )
    for index, wavelength, grid in ((1, 1.01, (24, 88, 0.04)), (2, 1.054, (36, 84, 0.02))):
        yield Case(
            f'maud-own-scan-bank-{index}',
            '.mdb',
            'maud',
            distinct,
            maud_expected(wavelength, active=True),
            str(index),
            choices,
            grid=grid,
        )
    yield Case(
        'maud-genuine-no-scan',
        '.cif',
        'maud',
        'data_defaults\n' + first + second,
        maud_expected(1.054, active=True),
        '2',
        choices,
        grid=(10, 150, 0.02),
    )


def maud_angle_cases():
    device = maud_device('tube', wavelength=1.054, active=False)
    expected = maud_expected(1.054, active=False)
    # The receiver has a held 6-degree angle. The source pair differs only in the angle record.
    for suffix in ('.par', '.mdb', '.cif'):
        yield Case(
            f'maud{suffix}-tube-declared-zero',
            suffix,
            'maud',
            'data_tube\n' + device + '_pd_instr_2theta_monochr_pre 0\n',
            expected | {MONOCHROMATOR: 0},
        )
    mixed = named_block('native', native.cif_text(native.CW_LAW, {})) + 'data_tube\n' + device
    for name, angle in (('omitted', None), ('zero', 0), ('nonzero', 27.5)):
        tags = {} if angle is None else {MONOCHROMATOR: angle}
        tail = '' if angle is None else f'_pd_instr_2theta_monochr_post {angle}\n'
        yield Case(
            f'maud-cif-mixed-angle-{name}',
            '.cif',
            'cif',
            mixed + tail,
            expected | tags,
            bank='tube',
            banks=('native', 'tube'),
        )


CASES = (*cif_cases(), *fullprof_cases(), *gsas_cases(), *maud_cases(), *maud_angle_cases())


def receiver_fields(case):
    if case.tof:
        if case.expected.get(native.LAW) == 'crossover':
            original = (
                native.CROSSOVER | {native.QUADRATIC: 0} | dict.fromkeys(native.TOF_RATES, 0)
            )
            original[THERMAL] = f'{TOF_OFFSETS[THERMAL]}()'
        else:
            original = dict(native.TOF_LAW)
        if case.expected.get(native.LAW) == 'crossover':
            thermal_linear = '_instrument.calib_d_to_tof_thermal_linear'
            original[thermal_linear] = 0.98 * case.expected[thermal_linear]
        original |= {
            native.DIFC: 0.98 * case.expected[native.DIFC],
            native.TOF_ZERO: f'{TOF_OFFSETS[native.TOF_ZERO]}()',
        }
    else:
        original = native.CW_LAW | {tag: f'{value}()' for tag, value in CW_OFFSETS.items()}
        original |= SETUP | {native.WAVELENGTH: 0.99, PROBE: case.expected[PROBE]}
        if case.expected[PROBE] == 'neutron':
            for tag in (native.SECOND, native.RATIO, *SETUP):
                original.pop(tag)
    return original | case.receiver


def project(case, fields, knots):
    fallback = {}
    if knots:
        fallback = native.TOF_WIDTHS | native.TOF_RATES if case.tof else native.CW_TERMS
    if case.tof:
        difc = case.expected[native.DIFC]
        lo, hi = 0.58 * difc, 1.04 * difc
        grid = (lo, hi, (hi - lo) / 639)
    else:
        grid = native.default_grid(tof=False)
    return native.make_project(
        native.cif_text(fallback | fields | native.sample_terms(case.tof), knots),
        tof=case.tof,
        grid=grid,
    )


def source_path(root, case):
    return root / ('instrument' + case.suffix)


def stage(root, case):
    root.mkdir(exist_ok=True, parents=True)
    source_path(root, case).write_text(case.text)
    prepared = project(case, receiver_fields(case), {})
    # The overflow witness is testing the instrument boundary, even if its native
    # control has no in-range peak. Calculate to canonicalize derived columns.
    prepared.calculate()
    prepared.save_as(root / 'before')


def experiment_block(root):
    return gemmi.cif.read_string(native.experiment_bytes(root).decode()).sole_block()


def token(block, tag):
    return gemmi.cif.as_string(block.find_value(tag) or '')


def numeric(value):
    found = NUMERIC.fullmatch(str(value))
    return float(found[1]) if found else None


def expected_fields(case):
    fields = {tag: value for tag, value in case.expected.items() if value not in {'.', '?'}}
    old = receiver_fields(case)
    for tag in (*OFFSET_TAGS, *SETUP):
        if tag in old and tag not in fields:
            fields[tag] = old[tag]
    return fields


def assert_values(case, fields, block, receiver):
    inactive_polynomial = {native.QUADRATIC, *native.TOF_RATES}
    if case.expected.get(native.LAW) == 'crossover':
        fields |= dict.fromkeys(inactive_polynomial, 0)
    if not case.tof and case.expected[PROBE] == 'xray':
        fields.setdefault(native.RATIO, 0)
    scope = {
        native.KIND: 'law',
        native.LAW: 'polynomial',
        GAUSS: 'tan_theta',
        LORENTZ: 'tan_theta',
    }
    reported = set(map(gemmi.cif.as_string, block.find_values('_instrument_file_item.tag')))
    for tag, wanted in fields.items():
        actual = token(block, tag)
        wanted_number = numeric(wanted)
        if wanted_number is not None:
            measured = numeric(actual) if actual else 0
            assert measured == pytest.approx(wanted_number, rel=5e-6, abs=1e-10), (
                f'{case.name} must persist the chosen value of {tag}, got {actual!r}.'
            )
        elif tag.startswith((
            '_experiment_type.',
            '_peak_profile.',
            '_instrument_profile.',
            '_instrument.',
        )):
            assert (actual or scope.get(tag)) == str(wanted).strip("'"), (
                f'{case.name} must persist the chosen selector {tag}, got {actual!r}.'
            )
        if tag == MONOCHROMATOR:
            assert (tag in reported) == (tag in case.expected), (
                f'{case.name} must attribute the monochromator angle to an explicit source item.'
            )
        if tag in OFFSET_TAGS:
            assert tag not in reported, (
                f'{case.name} must keep the offset {tag} outside the source record.'
            )
            if token(receiver, tag):
                assert actual.endswith('()') == token(receiver, tag).endswith('()'), (
                    f'{case.name} must preserve the receiving free state of offset {tag}.'
                )
    for name, authored in case.knots.items():
        if name == 'id':
            continue
        values = tuple(map(float, block.find_values(f'_instrument_profile_table.{name}')))
        assert values == authored, f'{case.name} must keep the validated table column {name}.'
    assert bool(block.find('_instrument_profile_table.', ['broad_lorentz_fwhm'])) == bool(
        case.knots
    ), f'{case.name} must save only the selected law or table.'


def assert_maud_grid(case, block):
    low, high, step = case.grid
    note = token(block, '_instrument_file.note')
    assert f'{low:.1f}\u2013{high:.1f}°' in note and f'steps of {step:g}°' in note, (
        f'{case.name} must record the range and step of its own scan, got {note!r}.'
    )
    if case.name == 'maud-genuine-no-scan':
        assert 'no pattern' in note, 'A genuine MAUD no-scan bank must name its default grid.'
    elif not case.name.endswith('split-range'):
        assert 'no pattern' not in note, 'A present MAUD scan must be used for conversion.'
    apertures = tuple(float(token(block, tag)) for tag in FCJ)
    assert sum(apertures) > 0, 'A source with MAUD asymmetry must give nonzero FCJ apertures.'
    model = replace(
        maud.read_fixture(FIXTURES / 'maud_asymmetry/shared.par'),
        mixing=(0, 0.005),
    )
    errors = []
    for centre in low + (np.arange(10) + 0.5) * (high - low) / 10:
        if centre >= 90:
            continue
        width, mixing = maud.width_and_mixing(centre, model)
        reach = abs(model.truncation) + 20 * width
        axis = centre - reach + np.arange(int(2 * reach / step) + 1) * step
        plain = maud.pseudo_voigt(axis - centre, width, mixing)
        target = maud.maud_asymmetry(axis, plain, model)
        converted = maud.fcj_profile(axis, centre, width, mixing, apertures)
        errors.append(maud.relative_l2(converted, target))
    rms = np.sqrt(np.mean(np.square(errors)))
    assert rms < MAUD_RMS_LIMITS[case.grid], (
        f'{case.name} must reproduce the independently bounded MAUD profile, RMS {rms:g}.'
    )
    return dict(zip(FCJ, apertures, strict=True))


def assert_replaced(case, root, accepted, error, saved):
    assert accepted, f'{case.name} must admit the chosen complete bank. {error}'
    block = experiment_block(saved)
    assert token(block, '_instrument_file.name') == source_path(root, case).name, (
        f'{case.name} must keep the source filename on save.'
    )
    assert token(block, '_instrument_file.format') == case.format, (
        f'{case.name} must detect the actual source format.'
    )
    assert token(block, '_instrument_file.bank') == case.expected_bank, (
        f'{case.name} must record the identifier of the selected source bank.'
    )
    fields = expected_fields(case)
    for tag in case.converted:
        fields[tag] = six_digits(fields[tag])
        actual = token(block, tag)
        assert numeric(actual) == fields[tag], (
            f'{case.name} must save converted {tag} as {fields[tag]}, got {actual!r}.'
        )
    assert_values(case, fields, block, experiment_block(root / 'before'))
    if case.grid:
        fields |= assert_maud_grid(case, block)
    # The reference already has the source values at their required saved precision.
    direct = project(case, fields, case.knots)
    direct.save_as(root / 'reference')
    reference = native.profile(edi.Project.load(root / 'reference'))
    reopened = edi.Project.load(saved)
    if len(case.banks) == 1 and case.expected_bank:
        reopen_target = root / 'reopened'
        reopened.save_as(reopen_target)
        assert (
            token(experiment_block(reopen_target), '_instrument_file.bank') == case.expected_bank
        ), f'{case.name} must retain its single declared bank after native reopen.'
    sample = reopened.experiments['bank'].microstructure['phase'].size_gauss
    assert sample.value == 0.023 and sample.free, 'Instrument admission must preserve the sample.'
    actual = native.profile(reopened)
    delta = np.linalg.norm(actual - reference) / np.linalg.norm(reference)
    assert delta < 1e-8, (
        f'{case.name} must reproduce every source-bank profile value, L2 {delta:g}.'
    )


def assert_refused(case, root, accepted, error, saved=None):
    assert not accepted, f'{case.name} must refuse the invalid or ambiguous selected source.'
    assert re.search(case.diagnostic, error.replace(str(root), '')), (
        f'{case.name} must name its selection or calibration conflict: {error}'
    )
    if saved is not None:
        assert native.experiment_bytes(saved) == native.experiment_bytes(root / 'before'), (
            f'{case.name} refusal must preserve the entire live experiment through Save As.'
        )
