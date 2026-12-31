"""Equivalent numeric tokens and independently selected instrument-bank specimens."""

from __future__ import annotations

import math
import re
from dataclasses import dataclass, replace

import gemmi

from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_source_banks as banks


def base(name):
    return next(case for case in banks.CASES if case.name == name)


def changed(case, name, text, **overrides):
    return replace(case, name=f'decode-{name}', text=text, **overrides)


def replace_last(text, old, new):
    first, separator, last = text.rpartition(old)
    if not separator:
        raise ValueError(f'The test source must contain the selected record {old!r}.')
    return first + new + last


def numeric_cases():
    sources = (
        ('cif', base('cif-framing-comment'), f'{native.WIDTH} ', '0.028'),
        ('irf', base('irf-cw-preserves-receiver-shifts'), '0.012 0.001 ', '0.028'),
        ('prm', base('gsas.prm-bank-1'), 'INS  1PRCF 2   ', '2.212000E+02'),
        ('iparm', base('gsas.iparm-bank-2'), 'INS  2PRCF 2   ', '1.701000E+03'),
        ('instprm', base('instprm-bank-2'), 'W:', '211'),
        *(
            (f'maud-{suffix}', base(f'maud.{suffix}-bank-2'), '\n', '0.00252935')
            for suffix in ('par', 'mdb', 'cif')
        ),
    )
    for name, case, prefix, raw in sources:
        text = case.text
        if name == 'cif':
            text = native.cif_text(case.expected, {})
        decimal = f'{float(raw):g}'
        for lexical, value, invalid in (
            ('unknown', '?', True),
            ('inapplicable', '.', True),
            ('quoted', f"'{decimal}'", True),
            ('uncertainty', f'{decimal}(2)', name in {'irf', 'prm', 'iparm', 'instprm'}),
        ):
            # CIF standard uncertainties preserve the nominal value. Quoted values
            # are character data, and the other formats have no uncertainty suffix.
            updated = replace_last(text, prefix + raw, prefix + value)
            yield changed(
                case,
                f'{name}-required-width-{lexical}',
                updated,
                diagnostic=(
                    r'(?i)number|coefficient|caglioti|width|sigma|missing|invalid|'
                    r'profile|directive|unsupported record'
                )
                if invalid
                else '',
            )


def nullable_offsets():
    cw = native.CW_LAW
    for spelling, raw in (('unknown', '?'), ('inapplicable', '.'), ('quoted-null', "'?'")):
        fields = cw | {native.CW_ZERO: raw}
        yield banks.cif_case(
            f'decode-cif-optional-zero-{spelling}',
            fields,
            diagnostic=r'(?i)number|offset|invalid' if spelling == 'quoted-null' else '',
        )
        for suffix in ('par', 'mdb', 'cif'):
            case = base(f'maud.{suffix}-bank-2')
            expected = {
                key: value for key, value in case.expected.items() if key != native.CW_ZERO
            }
            body = re.sub(r'(?m)^_riet_par_2-theta_offset [^\n]+\n', '', case.text)
            yield changed(
                case,
                f'maud-{suffix}-optional-zero-{spelling}',
                body + f'_riet_par_2-theta_offset {raw}\n',
                expected=expected,
                diagnostic=r'(?i)number|offset|invalid' if spelling == 'quoted-null' else '',
            )


def table_cases():
    for geometry, fields, knots in (
        ('cw', native.CW_TABLE, native.CW_KNOTS),
        ('tof', native.TOF_TABLE, native.TOF_KNOTS),
    ):
        for column in knots:
            if column == 'centre_shift':
                continue
            yield banks.cif_case(
                f'decode-cif-{geometry}-missing-{column}',
                fields,
                text=native.cif_text(fields, {k: v for k, v in knots.items() if k != column}),
                diagnostic=rf'(?i){column}|table|axis',
            )


DUPLICATE_BANK = r'(?i)duplicate|repeat|ambiguous|not unique|multiple.*bank|same.*name'


def selection_cases():
    cif = base('cif-bank-unknown')
    second = cif.text[cif.text.index('data_second') :]
    first = cif.text[: cif.text.index('data_second')]
    yield changed(
        cif,
        'cif-duplicate-bank',
        first + second + second.replace('1.01', '1.04', 1),
        bank='second',
        diagnostic=DUPLICATE_BANK,
    )
    yield changed(
        cif,
        'cif-unique-bank-with-edited-sibling',
        first.replace('0.97', '1.077') + second,
        bank='second',
        diagnostic='',
    )
    text = native.cif_text(native.CW_LAW, {}).replace(
        'data_bank\n',
        "data_bank\n_metadata.description 'owner's _riet_par_caglioti_value archive'\n",
        1,
    )
    yield banks.cif_case('decode-cif-delimited-apostrophe', native.CW_LAW, text=text)

    for suffix, chosen, old, new in (
        ('prm', 1, '34622.11', '35001.71'),
        ('iparm', 2, '48235.19', '47123.1'),
    ):
        case = base(f'gsas.{suffix}-bank-{chosen}')
        yield changed(case, f'{suffix}-altered-sibling', case.text.replace(old, new))
    gsas = base('instprm-bank-2')
    heading, bank2 = gsas.text.split('#Bank 2:', 1)
    for name, bad in (
        ('missing-colon', 'Malformed item'),
        ('repeated-key', 'W: 271'),
        ('multiline-item', "pdabc:'''unreadable'''"),
    ):
        yield changed(gsas, f'instprm-sibling-{name}', heading + bad + '\n#Bank 2:' + bank2)
    yield changed(
        gsas,
        'instprm-duplicate-bank',
        gsas.text + '#Bank 2:' + bank2.replace('1.023', '1.09'),
        diagnostic=DUPLICATE_BANK,
    )

    pearl = (banks.FULLPROF / 'res5/PEARL_ISIS.irf').read_text()
    pearl = pearl[pearl.index('NPROF  9') :]
    offsets = {key: value for key, value in native.TOF_LAW.items() if key != native.TOF_ZERO}
    pearl_expected = offsets | {
        native.DIFC: 4678.414,
        native.QUADRATIC: 1.491,
        banks.BANK_ANGLE: 90,
        '_instrument_profile.broad_gauss_sigma_0': 0,
        '_instrument_profile.broad_gauss_sigma_1': 92.069,
        '_instrument_profile.broad_gauss_sigma_2': 0,
        '_instrument_profile.broad_lorentz_gamma_0': 0,
        '_instrument_profile.broad_lorentz_gamma_1': 4.937,
        '_instrument_profile.broad_lorentz_gamma_2': 0,
        '_instrument_profile.rise_alpha_0': 0,
        '_instrument_profile.rise_alpha_1': 0.248176,
        '_instrument_profile.decay_beta_0': 0.025080,
        '_instrument_profile.decay_beta_1': 0.030461,
    }
    irf = banks.Case(
        'decode-irf-two-polynomial-banks',
        '.irf',
        'fullprof-irf',
        pearl.replace('4678.414', '4801.2') + pearl,
        pearl_expected,
        '2',
        ('1', '2'),
    )
    yield irf
    for name, bad in (
        ('d2tot', pearl.replace('END\n', 'D2TOT 4650 19 1.264 2.363\nEND\n')),
        ('nprof-ten', pearl.replace('NPROF  9', 'NPROF 10')),
    ):
        yield changed(irf, f'irf-sibling-{name}', bad + pearl)
    table = (banks.FULLPROF / 'res5-table/pearl-table.irf').read_text()
    yield changed(
        irf,
        'irf-nonnumeric-table-count',
        table.replace('LIST_SIG_GAM_ALF_BET_SHIFT 7', 'LIST_SIG_GAM_ALF_BET_SHIFT malformed'),
        bank='',
        banks=('',),
        diagnostic=r'(?i)count|number|malformed|table',
    )
    cross = base('irf-crossover-keeps-both-zeros')
    yield changed(
        cross,
        'irf-unsupported-crossover-reciprocal',
        cross.text.replace('D2TOF  7478.332 0.0', 'D2TOF  7478.332 0.0 0.18 0'),
        diagnostic=r'(?i)reciprocal|d2tof',
    )


def maud_token_cases():
    active = banks.maud_device('chosen', wavelength=1.054, active=True)
    inactive = banks.maud_device('sibling', wavelength=0.98, active=False)
    grid = (36, 84, 0.02)
    scan = banks.measured_scan(*grid)
    inline = scan.replace(
        '_pd_meas_intensity_total\n36.00000 10', '_pd_meas_intensity_total 36.00000 10'
    )
    quoted = "_metadata.description '_diffrn_measurement_device'\n"
    semicolon = (
        '_metadata.description\n;\n_diffrn_measurement_device fake\n'
        'loop_\n_pd_meas_position\n10\n20\n;\n'
    )
    split = '_pd_proc_2theta_range_min 36\n' + active + '_pd_proc_2theta_range_max 84\n'
    expected = banks.maud_expected(1.054, active=True)
    for suffix in ('par', 'mdb', 'cif'):
        for name, body in (
            ('quoted-device', quoted + active + scan),
            ('semicolon-device-and-scan', semicolon + active + scan),
            ('inline-scan-values', active + inline),
            ('split-range', split),
            ('changed-sibling', active + scan),
        ):
            sibling = inactive
            if name == 'changed-sibling':
                sibling = inactive.replace("'Caglioti PV'", "'Unsupported sibling model'")
            yield banks.Case(
                f'decode-maud-{suffix}-{name}',
                f'.{suffix}',
                'maud',
                'data_first\n' + sibling + 'data_second\n' + body,
                expected,
                '2',
                ('1', '2'),
                grid=grid,
            )


def setup_cases():
    gsas = base('instprm-bank-2')
    expected = gsas.expected | {banks.PROBE: 'xray'}
    source = gsas.text.replace('Type:PNC', 'Type:PXC')
    yield changed(gsas, 'instprm-omitted-xray-setup', source, expected=expected)
    yield changed(
        gsas,
        'instprm-declared-xray-polarization',
        source + 'Polariz.:0.64\n',
        # GSAS-II states P in P + (1-P) cos²(2θ). Edi stores the complement.
        expected=expected | {banks.POLARIZATION: 1 - 0.64},
        converted=(*gsas.converted, banks.POLARIZATION),
    )

    for lexical, value in (('unknown', '?'), ('inapplicable', '.')):
        yield changed(
            gsas,
            f'instprm-optional-zero-{lexical}',
            gsas.text.replace('Zero:-0.083', f'Zero:{value}'),
            diagnostic=r'(?i)number|offset|zero|invalid',
        )

    # GSAS CW ICONS has a fixed ten-character zero field in centidegrees.
    setup = native.CW_LAW.copy()
    for tag in (native.CW_ZERO, native.SECOND, banks.POLARIZATION, banks.MONOCHROMATOR):
        setup.pop(tag)
    variance = 8 * math.log(2) / 10000
    setup |= {
        native.WAVELENGTH: 1.01,
        native.RATIO: 0,
        '_instrument_profile.broad_gauss_u': 210 * variance,
        '_instrument_profile.broad_gauss_v': 21 * variance,
        native.WIDTH: 260 * variance,
        '_instrument_profile.broad_lorentz_x': 0.028,
        '_instrument_profile.broad_lorentz_y': 0.023,
        '_instrument_profile.broad_lorentz_z': 0,
    }
    for suffix in ('.prm', '.iparm'):
        for label, raw, chosen in (
            ('cw-zero-blank', '', ''),
            ('cw-zero-declared', '-19', ''),
            ('single-bank-explicit', '-19', '1'),
        ):
            text = (
                'INS   BANK  1\nINS   HTYPE   PXCR\n'
                f'INS  1 ICONS{"1.01":>10}{"0":>10}{raw:>10}\n'
                'INS  1PRCF      2    5 0.001\n'
                'INS  1PRCF 1   210 21 260 2.3\n'
                'INS  1PRCF 2   2.8\n'
            )
            expected_cw = setup | ({native.CW_ZERO: float(raw) / 100} if raw else {})
            yield banks.Case(
                f'decode-gsas{suffix}-{label}',
                suffix,
                'gsas-prm',
                text,
                expected_cw,
                bank=chosen,
                banks=('1',),
                converted=(
                    (*banks.GSAS_CW_WIDTH_CONVERSIONS, native.CW_ZERO)
                    if raw
                    else banks.GSAS_CW_WIDTH_CONVERSIONS
                ),
            )


def singleton_instprm_cases():
    case = base('instprm-bank-2')
    heading = '#GSAS-II instrument\n'
    values = case.text.split('#Bank 2:\n', 1)[1]
    # The GSAS-II writer can emit the generic heading and numeric Bank item independently.
    for name, text, bank, choices in (
        ('unnamed', heading + values, '', ('',)),
        ('section', heading + '#Bank 2:\n' + values, '', ('2',)),
        ('item', heading + values + 'Bank:2.0\n', '', ('2',)),
        ('item-explicit', heading + values + 'Bank:2.0\n', '2', ('2',)),
    ):
        yield changed(case, f'instprm-single-{name}', text, bank=bank, banks=choices)


CASES = (
    *numeric_cases(),
    *nullable_offsets(),
    *table_cases(),
    *selection_cases(),
    *maud_token_cases(),
    *setup_cases(),
    *singleton_instprm_cases(),
)


@dataclass(frozen=True)
class NativeTable:
    geometry: str
    column: str

    @property
    def name(self):
        return f'native-{self.geometry}-missing-{self.column}'

    @property
    def diagnostic(self):
        return rf'(?i){self.column}|resolution table|peak.table|table.*(?:column|axis)'


NATIVE_TABLES = tuple(
    NativeTable(geometry, col)
    for geometry, knots in (('cw', native.CW_KNOTS), ('tof', native.TOF_KNOTS))
    for col in knots
    if col != 'centre_shift'
)


def stage_native_table(root, table):
    case = base(f'cif-{table.geometry}-table-with-id')
    selected = banks.project(case, banks.expected_fields(case), case.knots)
    selected.save_as(root)
    experiment = root / 'experiments/bank.edi'
    document = gemmi.cif.read_file(str(experiment))
    document.sole_block().find_loop(f'_instrument_profile_table.{table.column}').erase()
    document.write_file(str(experiment))
    return case


def assert_native_refusal(table, accepted, error, source):
    assert not accepted, f'{table.name} must refuse a missing column before calculation.'
    assert re.search(table.diagnostic, error.replace(str(source), '')), (
        f'{table.name} must name the missing column in its refusal: {error}'
    )
