"""One-record edits of independently specified instrument controls."""

from __future__ import annotations

import re
from dataclasses import replace

from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_decode_boundary as decode
from tests.fixtures import instrument_grammar as grammar
from tests.fixtures import instrument_source_banks as banks


def control(name):
    specimen = next(case for case in grammar.CASES if case.name == name and not case.refuse)
    return replace(specimen.source, name=f'records-{name}')


def append(case, label, record, *, refuse=False):
    return grammar.changed(case, label, case.text + record, refuse=refuse)


def cif_records():
    for version in ('cif11', 'cif2'):
        case = control(version)
        yield append(case, 'audit-metadata', "_audit_creation_method 'facility writer'\n")
        yield append(case, 'empty-loop', 'loop_\n', refuse=True)
        yield append(case, 'wrong-mode-calibration', f'{native.DIFC} invalid\n', refuse=True)
        yield append(case, 'conflicting-width', f'{native.WIDTH.upper()} 0.051\n', refuse=True)

    for name in ('pdcif', 'pdcif-underscore'):
        case = control(name)
        yield append(case, 'audit-metadata', "_audit_creation_method 'facility writer'\n")
        yield append(case, 'empty-loop', 'loop_\n', refuse=True)
        yield append(case, 'conflicting-linear', f'{native.DIFC} 31000\n', refuse=True)
        yield append(case, 'dangling-coefficient', '_pd_calib_d_to_tof.coeff\n', refuse=True)

    # The pdCIF writer example includes a coefficient uncertainty in the same row.
    case = control('pdcif')
    old = '_pd_calib_d_to_tof.coeff\n0 17.25\n1 31654.25\n2 -0.75\n'
    rows = '_pd_calib_d_to_tof.coeff\n_pd_calib_d_to_tof.coeff_su\n'
    rows += '0 17.25 0.06\n1 31654.25 0.07\n2 -0.75 0.08\n'
    with_su = grammar.edit(case, 'uncertainty-column', old, rows)
    yield with_su
    yield grammar.edit(
        with_su.source,
        'invalid-metadata',
        '31654.25 0.07',
        '31654.25 invalid',
        refuse=True,
    )


def fullprof_records():
    tof = control('irf-lookup')
    d2tof = 'D2TOF 4678.414 1.491 0.0 3.033'
    zfirst = 'ZD2TOF 3.033 4678.414 1.491'
    for label, good, other in (
        ('d-first', d2tof, zfirst.replace('4678.414', '4801')),
        ('z-first', zfirst, d2tof.replace('4678.414', '4801')),
    ):
        case = replace(tof, name=f'records-irf-{label}', text=tof.text.replace(d2tof, good))
        yield grammar.Specimen(case)
        yield grammar.edit(case, 'alias-conflict', good, f'{good}\n{other}', refuse=True)
    yield grammar.edit(tof, 'extra-row', 'END\n', '5 801 21 0.05 0.02 0\nEND\n', refuse=True)

    cw = control('irf-cw-preserves-receiver-shifts')
    yield append(cw, 'title', 'TITLE facility instrument\n')
    widths = '0.012 0.001 0.028 0.020 0.014 0.031'
    keyed = widths.replace('0.020', '200').replace('0.014', '1.4')
    for law in (1, 2, 3):
        case = replace(cw, name=f'records-irf-keyed-{law}')
        row = widths if law == 1 else keyed
        if law == 3:
            row = row.replace('0.012 0.001', '120 0.1')
        expected = cw.expected.copy()
        if law >= 2:
            expected |= {banks.LORENTZ: 'two_theta'}
        if law == 3:
            expected |= {banks.GAUSS: 'two_theta'}
        # The CrysFML writer's keyed law uses 2θ/100, so convert to degrees.
        yield grammar.changed(
            case,
            'declared-law',
            cw.text.replace(', Res=1', '').replace(
                widths, f'IRFTYPE TCH_pV_IRF{law}\nUVWXYZ {row}'
            ),
            expected=expected,
        )
    yield grammar.edit(cw, 'doublet-only-second', widths, 'UVWXYZ2 ' + widths, refuse=True)
    yield grammar.edit(cw, 'second-disagrees', widths, widths + '\nUVWXYZ2 ' + keyed, refuse=True)

    knots = {name: values for name, values in native.CW_KNOTS.items() if name != 'centre_shift'}
    fields = {
        tag: value
        for tag, value in cw.expected.items()
        if tag not in native.CW_TERMS and tag not in {*banks.FCJ, native.SECOND}
    }
    fields |= {native.KIND: 'table', banks.TYPE: 'cwl-tch-pseudo-voigt', native.RATIO: 0}
    text = (
        'Standalone CW instrument, Res=4\nJOBT XRAY\nWAVE 1.01\nPROF 7 0 0 0\nCTHM 0.25\n'
        '2\n10 0.25 0.05\n170 0.47 0.13\n'
    )
    table = banks.Case('records-irf-cw-table', '.irf', 'fullprof-irf', text, fields, knots=knots)
    yield grammar.Specimen(table)
    written = grammar.edit(table, 'writer-count', '\n2\n', '\nN_POINTS 2\n')
    yield written
    yield grammar.edit(written.source, 'inferred-law', ', Res=4', '')


def gsas_records():
    for ending, bank in (('prm', 1), ('iparm', 2)):
        case = control(ending)
        marker = f'INS  {bank}PRCF 4'
        line = next(row for row in case.text.splitlines() if row.startswith(marker))
        for label, extra, refuse in (
            ('orphan-profile-row', f'INS  {bank}PRCF 6   invalid', True),
            ('invalid-radiation-id', f'INS  {bank} IRAD   invalid', True),
            ('instrument-name', f'INS  {bank}INAME  HRPD calibration', False),
            ('conflicting-radiation-id', f'INS  {bank} IRAD   0\nINS  {bank} IRAD   1', True),
        ):
            yield grammar.edit(case, label, line, line + '\n' + extra, refuse=refuse)

        alternate = replace(
            case,
            name=f'records-{ending}-numbered-set',
            text=re.sub(rf'(?m)^INS  {bank}PRCF ', f'INS  {bank}PRCF1', case.text),
        )
        yield grammar.Specimen(alternate)
        row_four = line.replace('PRCF 4', 'PRCF14')
        yield grammar.edit(
            alternate,
            'orphan-profile-row',
            row_four,
            f'{row_four}\nINS  {bank}PRCF16   invalid',
            refuse=True,
        )

        cw = next(
            case for case in decode.CASES if case.name == f'decode-gsas.{ending}-cw-zero-declared'
        )
        neutron = replace(
            cw,
            name=f'records-{ending}-neutron',
            text=cw.text.replace('PXCR', 'PNCR'),
            expected=cw.expected | {banks.PROBE: 'neutron'},
        )
        yield grammar.Specimen(neutron)
        yield append(neutron, 'numeric-azimuth', 'INS  1DETAZM  12.5\n')
        yield append(neutron, 'invalid-azimuth', 'INS  1DETAZM  invalid\n', refuse=True)

    tof = control('instprm-tof')
    generic = replace(
        tof, name='records-instprm-tof-generic', text=tof.text.replace('#Bank 1:\n', '')
    )
    for case in (tof, generic):
        for label, record, refuse in (
            ('writer-radius', 'Gonio. radius:200\n', False),
            ('writer-name', 'InstrName:HRPD reference\n', False),
            ('invalid-radius', 'Gonio. radius:bad\n', True),
            ('duplicate-name', 'InstrName:first;InstrName:second\n', True),
            ('conflicting-width', 'sig-1:310\n', True),
            ('empty-record', ';\n', True),
        ):
            yield append(case, label, record, refuse=refuse)


def maud_records():
    marker = '#end_subordinateObject_Diffraction Instrument\n'
    for extension in ('par', 'mdb', 'cif'):
        case = control(f'maud-{extension}')
        framed = replace(case, text=case.text + marker)
        yield grammar.Specimen(framed)
        for label, record, refuse in (
            ('empty-loop', 'loop_\n', True),
            ('empty-column-loop', 'loop_\n_diffrn_radiation_wavelength_id\n', True),
            ('writer-wavelength-id', "_diffrn_radiation_wavelength_id 'lambda-1'\n", False),
            ('conflicting-radiation', '_diffrn_radiation_type neutron\n', True),
        ):
            yield grammar.edit(framed, label, marker, record + marker, refuse=refuse)
        yield grammar.edit(
            framed,
            'invalid-wavelength-weight',
            '_diffrn_radiation_wavelength_wt 1\n',
            '_diffrn_radiation_wavelength_wt bad\n',
            refuse=True,
        )

    standalone = control('maud-cif')
    mixed = banks.named_block('native', native.cif_text(native.CW_LAW, {})) + standalone.text
    for case in (
        standalone,
        replace(
            standalone,
            name='records-maud-cif-mixed',
            text=mixed,
            format='cif',
            bank='shared',
            banks=('native', 'shared'),
        ),
    ):
        cif2 = replace(case, text=grammar.CIF2 + case.text)
        yield grammar.Specimen(replace(cif2, name=cif2.name + '-cif2'))
        # CIF2 canonical caseless matching maps long s and the ff ligature.
        for label, item, equivalent in (
            ('normalized-device', '_diffrn_measurement_device', '_diffrn_mea\u017furement_device'),
            ('normalized-vector', '_riet_par_caglioti_value', '_RIET_PAR_CAGLIOTI_VALUE'),
            ('expanded-device', '_diffrn_measurement_device', '_di\ufb00rn_measurement_device'),
        ):
            yield grammar.edit(cif2, label, item, equivalent)


CASES = (*cif_records(), *fullprof_records(), *gsas_records(), *maud_records())
