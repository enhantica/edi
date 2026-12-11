"""Finite instrument grammar partitions derived from published readers and syntax.

Numeric forms are alternatives for the same authored values. Each negative is
one record or token edit of the matching ordinary control. The grammar sources
and the distinction between lexical and instrument-schema validity are in
instrument_resolution/README.md.
"""

from __future__ import annotations

import json
import re
import string
from dataclasses import dataclass, replace
from decimal import Decimal
from itertools import starmap
from random import Random

from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_decode_boundary as decode
from tests.fixtures import instrument_source_banks as banks

SEED = 77025
CIF2 = '#\\#CIF_2.0\n'
LINE_ENDS = ('\n', '\r\n', '\r')
CIF_DELIMITERS = (' ', '\t', '\n', '\r\n', '\r', ' # comment\n')
CIF_FORMS = ('plain', 'padded', 'exponent', 'dot', 'fraction', 'uncertainty', 'zero-exponent')
FORTRAN_FORMS = (
    'plain',
    'padded',
    'exponent',
    'dot',
    'fraction',
    'd',
    'signed-exp',
)
PYTHON_FORMS = (
    'plain',
    'padded',
    'exponent',
    'dot',
    'fraction',
    'grouped',
    'unicode',
    'zero-exponent',
)


@dataclass(frozen=True)
class Specimen:
    source: banks.Case
    refuse: bool = False

    @property
    def name(self):
        return self.source.name


def numeric(raw, form):
    value = Decimal(str(raw)).normalize()
    fixed = format(value, 'f')
    sign = '-' if value.is_signed() else '+'
    digits = fixed.lstrip('-')
    coefficient = ''.join(map(str, value.as_tuple().digits))
    exponent = value.as_tuple().exponent
    return {
        'plain': fixed,
        'padded': f'{sign}00{digits}',
        'exponent': f'{sign}{coefficient}e{exponent:+04d}',
        'dot': f'{sign}{coefficient}.E{exponent}',
        'fraction': f'{sign}.{coefficient}e{exponent + len(coefficient)}',
        'uncertainty': f'{sign}{coefficient}E{exponent:+d}(3)',
        'd': f'{sign}{coefficient}D{exponent:+d}',
        'signed-exp': f'{sign}{coefficient}.{exponent:+d}',
        'grouped': f'{sign}0_0{digits}e+0_0',
        'unicode': fixed.translate(str.maketrans(string.digits, '٠١٢٣٤٥٦٧٨٩')),
        'zero-exponent': '0e+1000000000' if not value else fixed,
    }[form]


def spelling_rows(forms, width):
    for form in forms[1:]:
        yield form, [form] * width
    rng = Random(SEED)  # noqa: S311
    yield 'mixed', rng.choices(forms, k=width)


def changed(case, name, text, *, refuse=False, **fields):
    if text == case.text:
        raise ValueError(f'{name} must edit its control source')
    return Specimen(replace(case, name=f'{case.name}-{name}', text=text, **fields), refuse)


def edit(case, name, old, new, **options):
    if case.text.count(old) != 1:
        raise ValueError(f'{case.name}/{name} needs exactly one target record: {old!r}')
    return changed(case, name, case.text.replace(old, new, 1), **options)


def value_mutations(case, before, value, after):
    for name, new in (
        ('single-quote', f"'{value}'"),
        ('double-quote', f'"{value}"'),
        ('text', 'invalid'),
    ):
        yield edit(case, name, before + value + after, before + new + after, refuse=True)


def cif_variants():
    for version, heading in (('cif11', ''), ('cif2', CIF2)):
        fields = native.CW_LAW
        case = banks.cif_case(version, fields, text=heading + native.cif_text(fields, {}))
        yield Specimen(case)
        slots = {key: value for key, value in fields.items() if isinstance(value, (int, float))}
        for name, forms in spelling_rows(CIF_FORMS, len(slots)):
            values = {
                key: numeric(value, form)
                for (key, value), form in zip(slots.items(), forms, strict=True)
            }
            yield changed(case, f'numeric-{name}', heading + native.cif_text(fields | values, {}))
        width = f'{native.WIDTH} {fields[native.WIDTH]}\n'
        for index, separator in enumerate(CIF_DELIMITERS[1:]):
            yield edit(case, f'separator-{index}', width, width.replace(' ', separator, 1))
        for index, eol in enumerate(LINE_ENDS[1:]):
            yield changed(case, f'line-ending-{index}', case.text.replace('\n', eol))
        for name, body in (
            (
                'apostrophe',
                "_metadata.note 'owner's instrument'\n"
                if not heading
                else '_metadata.note "owner\'s instrument"\n',
            ),
            ('semicolon', '_metadata.note\n;\ndata_other\nloop_\n;\n'),
            ('save-frame', 'save_metadata\n_metadata.note "instrument record"\nsave_\n'),
            ('inline', '_metadata.one 1 _metadata.two 2\n'),
        ):
            yield changed(case, name, case.text + body)
        yield from value_mutations(case, f'{native.WIDTH} ', str(fields[native.WIDTH]), '\n')
        yield edit(case, 'repeated-item', width, width + width.upper(), refuse=True)
        yield edit(case, 'scalar-in-loop', width, f'loop_\n{width}0.032\n', refuse=True)
        yield edit(case, 'empty-block-code', 'data_bank\n', 'data_\n', refuse=True)
        yield edit(
            case,
            'unterminated-text',
            width,
            width + '_metadata.note\n;\ninstrument\n',
            refuse=True,
        )
        yield edit(
            case,
            'unterminated-frame',
            width,
            width + 'save_metadata\n_metadata.note 1\n',
            refuse=True,
        )
        if heading:
            compound = (
                """_metadata.note ['single' "double" '''three apostrophes''' """
                '{"nested": [1 2]}]\n'
            )
            frame = 'save_metadata\n' + compound + 'save_\n'
            framed = replace(case, name=version + '-compound-frame', text=case.text + frame)
            yield Specimen(framed)
            yield changed(case, 'bom', '\ufeff' + case.text)
            yield edit(
                framed,
                'nested-frame',
                compound,
                compound + 'save_child\n_metadata.child 2\nsave_\n',
                refuse=True,
            )
            yield edit(framed, 'unbalanced-compound', '[1 2]', '[1 2}', refuse=True)
            unicode_bank = replace(
                case,
                name='cif2-unicode',
                text=case.text.replace('data_bank', 'data_Å')
                + '\ndata_other\n_metadata.note metadata\n',
                banks=('Å',),
                bank='Å',
            )
            yield Specimen(unicode_bank)
            for name, equivalent in (('casefold', 'å'), ('canonical', 'A\u030a')):
                yield edit(
                    unicode_bank,
                    f'duplicate-block-{name}',
                    'data_other',
                    f'data_{equivalent}',
                    refuse=True,
                )
            unicode_items = replace(
                case,
                name='cif2-unicode-items',
                text=case.text + '_metadata.Å 1\n_metadata.other 2\n',
            )
            yield Specimen(unicode_items)
            yield edit(
                unicode_items,
                'canonical-item',
                '_metadata.other',
                '_metadata.a\u030a',
                refuse=True,
            )


def pdcif_variants():
    terms = {native.TOF_ZERO: 17.25, native.DIFC: 31654.25, native.QUADRATIC: -0.75}
    fields = {key: value for key, value in native.TOF_LAW.items() if key not in terms}
    body = native.cif_text(fields, {})
    # The pdCIF dictionary defines the polynomial exponent and coefficient columns.
    loop = 'loop_\n_pd_calib_d_to_tof.power\n_pd_calib_d_to_tof.coeff\n'
    values = tuple(terms.values())
    case = banks.cif_case(
        'pdcif', fields | terms, text=body + loop + '0 17.25\n1 31654.25\n2 -0.75\n'
    )
    yield Specimen(case)
    for index, form in enumerate(CIF_FORMS[:-1]):
        separator = CIF_DELIMITERS[index]
        rows = ''.join(
            f'{numeric(power, form)}{separator}{numeric(value, form)}\n'
            for power, value in enumerate(values)
        )
        yield changed(case, f'numeric-{form}', CIF2 + body + loop + rows)
    yield from value_mutations(case, '1 ', '31654.25', '\n')
    yield edit(case, 'quoted-power', '1 31654.25', "'1' 31654.25", refuse=True)
    yield edit(case, 'fractional-power', '1 31654.25', '1.00001 31654.25', refuse=True)
    yield edit(case, 'duplicate-power', '2 -0.75', '1 -0.75', refuse=True)
    yield edit(
        case, 'duplicate-column', 'loop_\n', 'loop_\n_PD_CALIB_D_TO_TOF.COEFF\n', refuse=True
    )
    yield edit(case, 'short-row', '2 -0.75', '2', refuse=True)

    yield edit(case, 'zero-power-exponent', '0 17.25', '0e+1000000000 17.25')
    old = '_pd_calib_d_to_tof.power\n_pd_calib_d_to_tof.coeff'
    legacy = replace(
        case, name='pdcif-underscore', text=case.text.replace(old, old.replace('.', '_'))
    )
    yield Specimen(legacy)
    yield from value_mutations(legacy, '1 ', '31654.25', '\n')
    yield edit(legacy, 'repeated-power', '2 -0.75', '1 -0.75', refuse=True)


def fullprof_variants():
    cw = decode.base('irf-cw-preserves-receiver-shifts')
    cw = replace(
        cw,
        text=cw.text.replace('0.021 0.037', '0.021 0.021'),
        expected=cw.expected | {banks.FCJ[1]: 0.021},
    )
    tof = decode.base('irf-crossover-keeps-both-zeros')
    for case, record_pattern in (
        (cw, r'^(?P<key>ASYM|CTHM)? *(?P<values>[0-9][0-9. ]+)$'),
        (
            tof,
            (
                r'^(?P<key>TOFRG|D2TOF|D2TOT|TWOTH|SIGMA|GAMMA|ALFBE|ALFBT) +'
                r'(?P<values>[-+0-9.eEdD ]+)$'
            ),
        ),
    ):
        records = tuple(re.finditer(record_pattern, case.text, re.MULTILINE))
        yield Specimen(case)
        for label, forms in spelling_rows(
            FORTRAN_FORMS, sum(len(record['values'].split()) for record in records)
        ):
            chosen = iter(forms)
            text = case.text
            for record in reversed(records):
                values = ' '.join(
                    numeric(value, next(chosen)) for value in record['values'].split()
                )
                text = text[: record.start('values')] + values + text[record.end('values') :]
            yield changed(case, f'numeric-{label}', text)
        for index, separator in enumerate(('   ', '\t', ',', ' , ', ',\t')):
            text = re.sub(
                record_pattern,
                lambda match, separator=separator: (
                    match[0][: match.start('values') - match.start()]
                    + separator.join(match['values'].split())
                ),
                case.text,
                flags=re.MULTILINE,
            )
            yield changed(case, f'separator-{index}', text)
        for index, eol in enumerate(LINE_ENDS[1:]):
            yield changed(case, f'line-ending-{index}', case.text.replace('\n', eol))
        target = records[0]['values'].split()[0]
        record = records[0][0]
        for name, repl in (
            ('quoted', f"'{target}'"),
            ('text', 'invalid'),
            ('null-slot', ',,'),
            ('early-terminator', '/'),
        ):
            yield edit(case, name, record, record.replace(target, repl, 1), refuse=True)
        for record in records:
            if record['key'] and record['key'] not in {'TOFRG', 'TWOTH'}:
                yield edit(
                    case,
                    f'duplicate-{record["key"].lower()}',
                    record[0],
                    record[0] + '\n' + record[0],
                    refuse=True,
                )
    yield edit(cw, 'repetition', 'ASYM 0.021 0.021', 'ASYM 2*0.021')
    yield edit(cw, 'terminator', 'ASYM 0.021 0.021', 'ASYM 0.021 0.021 /')
    yield edit(cw, 'missing-aperture', 'ASYM 0.021 0.021', 'ASYM 0.021', refuse=True)
    yield edit(tof, 'bad-terminator', 'END', 'END invalid', refuse=True)

    # A lookup is a fixed-count numeric table rather than a keyword/value record.
    text = (banks.FULLPROF / 'res5-table/pearl-table.irf').read_text(encoding='ascii')
    header, table = text.split('LIST_SIG_GAM_ALF_BET_SHIFT 7\n')
    rows = [line.split() for line in table.splitlines()[:-1]]
    columns = dict(
        zip(native.TOF_KNOTS, zip(*(map(float, row) for row in rows), strict=True), strict=True)
    )
    expected = native.TOF_TABLE | {
        native.DIFC: 4678.414,
        native.QUADRATIC: 1.491,
        banks.BANK_ANGLE: 90,
    }
    expected.pop(native.TOF_ZERO)
    lookup = banks.Case('irf-lookup', '.irf', 'fullprof-irf', text, expected, knots=columns)
    yield Specimen(lookup)
    for label, separator in (('tabs', '\t'), ('comma', ','), ('mixed', ', ')):
        data = '\n'.join(separator.join(row) for row in rows)
        yield changed(lookup, label, header + 'LIST_SIG_GAM_ALF_BET_SHIFT 7\n' + data + '\nEND\n')
    first = ' '.join(rows[0])
    yield from value_mutations(lookup, '\n', rows[0][0], ' ')
    yield edit(lookup, 'short-row', first, first.rsplit(maxsplit=1)[0], refuse=True)
    yield edit(
        lookup,
        'wrong-count',
        'LIST_SIG_GAM_ALF_BET_SHIFT 7',
        'LIST_SIG_GAM_ALF_BET_SHIFT 8',
        refuse=True,
    )


def instprm_variants():
    original = decode.base('instprm-bank-2')
    records = original.text.split('#Bank 2:\n', 1)[1] + 'Gonio.radius:200\nAzimuth:0\n'
    case = replace(
        original, name='instprm', text='#GSAS-II instrument\n#Bank 2:\n' + records, banks=('2',)
    )
    yield Specimen(case)
    slots = [line.partition(':') for line in records.splitlines()]
    for label, forms in spelling_rows(PYTHON_FORMS, len(slots) - 1):
        chosen = iter(forms)
        items = [
            f'{key}:{value if key == "Type" else numeric(value, next(chosen))}'
            for key, _, value in slots
        ]
        # CPython float() is also an executable oracle for these tokens.
        for (_, _, raw), item in zip(slots[1:], items[1:], strict=True):
            if float(item.split(':', 1)[1]) != float(raw):
                raise ValueError(f'Python numeric partition changes {raw}: {item}')
        yield changed(case, label, '#GSAS-II instrument\n#Bank 2:\n' + '\n'.join(items) + '\n')
    for label, header in (
        ('signed-header', '#Bank +2:'),
        ('grouped-header', '#Bank 0_2:'),
        ('unicode-header', '#Bank ٢:'),
        ('annotated-header', '#Bank 2: calibration'),
        ('padded-header', '#Bank   002   :'),
    ):
        if int(header.split(':')[0].split()[1]) != 2:
            raise ValueError(f'Python integer header must retain bank 2: {header}')
        yield edit(case, label, '#Bank 2:', header)
    for index, separator in enumerate((';', '; ', '\r\n', '\r')):
        yield changed(
            case,
            f'separator-{index}',
            '#GSAS-II instrument\n#Bank 2:\n' + separator.join(records.splitlines()) + '\n',
        )
    generic = '#GSAS-II instrument\n' + records + 'Bank:2.0\n'
    yield changed(case, 'generic-bank-item', generic)
    yield changed(case, 'header-and-different-bank-item', case.text + 'Bank:1.0\n')
    yield changed(
        case, 'character-metadata', case.text + 'InstrName:Standard;Diff-type:Debye-Scherrer\n'
    )
    for key in ('W', 'Zero', 'Gonio.radius', 'Azimuth'):
        raw = next(value for label, _, value in slots if label == key)
        for variant in value_mutations(case, key + ':', raw, '\n'):
            yield replace(variant, source=replace(variant.source, name=variant.name + '-' + key))
        yield edit(
            case, f'repeat-{key}', f'{key}:{raw}\n', f'{key}:{raw}\n{key}:{raw}\n', refuse=True
        )
    yield edit(case, 'fractional-header', '#Bank 2:', '#Bank 2.0:', refuse=True)
    yield edit(case, 'missing-record-colon', 'W:211', 'W 211', refuse=True)
    yield edit(case, 'empty-field', 'W:211', 'W:', refuse=True)
    yield edit(case, 'dangling-value', 'W:211\n', "W:'''211\n", refuse=True)
    yield edit(case, 'empty-record', 'W:211\n', 'W:211;;\n', refuse=True)


def instprm_tof_variants():
    reference = banks.FIXTURES / 'instrument_resolution/gsas-reference.json'
    values = json.loads(reference.read_text(encoding='ascii'))['profiles'][1]['instrument']
    expected = decode.base('gsas.prm-bank-1').expected
    records = ''.join(f'{key}:{value}\n' for key, value in values.items())
    case = banks.Case(
        'instprm-tof',
        '.instprm',
        'gsas-ii-instprm',
        '#GSAS-II instrument\n#Bank 1:\n' + records,
        expected,
        '1',
        ('1',),
    )
    yield Specimen(case)
    yield edit(case, 'unicode-bank-item', 'Bank:1\n', f'Bank:{numeric(1, "unicode")}.\u0660\n')
    yield edit(case, 'long-zero-exponent', 'Azimuth:0.0', 'Azimuth:0e+1000000000')
    for key in ('difC', 'sig-1', 'fltPath', 'Azimuth'):
        for variant in value_mutations(case, key + ':', str(values[key]), '\n'):
            yield replace(variant, source=replace(variant.source, name=variant.name + '-' + key))


def legacy_gsas_variants():
    for original, bank in (
        (decode.base('gsas.prm-bank-1'), 1),
        (decode.base('gsas.iparm-bank-2'), 2),
    ):
        case = replace(original, name=original.suffix[1:])
        yield Specimen(case)
        prefix = f'INS  {bank}PRCF 2'
        record = next(line for line in case.text.splitlines() if line.startswith(prefix))
        coefficients = record[len(prefix) :].split()
        for name, forms in spelling_rows(PYTHON_FORMS[:-1], len(coefficients)):
            values = starmap(numeric, zip(coefficients, forms, strict=True))
            yield edit(case, name, record, prefix + '   ' + ' '.join(values))
        for index, separator in enumerate(('\t', '  ', ' \t ')):
            yield edit(
                case, f'separator-{index}', record, prefix + '   ' + separator.join(coefficients)
            )
        for index, eol in enumerate(LINE_ENDS[1:]):
            yield changed(case, f'line-ending-{index}', case.text.replace('\n', eol))
        yield from value_mutations(case, prefix + '   ', coefficients[0], ' ')
        # Remove a required row value consumed by the GSAS-II PRCF reader.
        yield edit(case, 'short-profile-row', record, f'{prefix}   {coefficients[0]}', refuse=True)
        yield edit(case, 'duplicate-profile-row', record, record + '\n' + record, refuse=True)
        yield edit(
            case, 'broken-field-prefix', record, record.replace('PRCF 2', 'PRCF X'), refuse=True
        )


def maud_variants():
    width = '_riet_par_caglioti_value'
    wavelength = '_diffrn_radiation_wavelength'
    low = '_pd_proc_2theta_range_min'
    high = '_pd_proc_2theta_range_max'
    for suffix in ('par', 'mdb', 'cif'):
        base = decode.base(f'maud.{suffix}-bank-2')
        body = banks.maud_device('shared', wavelength=1.054, active=False, offset=0.19)
        case = replace(
            base,
            name=f'maud-{suffix}',
            text='data_shared\n' + body,
            bank='',
            banks=('',),
            expected=banks.maud_expected(1.054, active=False, offset=0.19),
        )
        yield Specimen(case)
        slots = (
            (wavelength + ' ', '1.054'),
            (width + '\n', '0.00252935'),
            ('_riet_par_gaussian_value\n', '0'),
        )
        for label, forms in spelling_rows(CIF_FORMS, len(slots)):
            text = case.text
            for (prefix, raw), form in zip(slots, forms, strict=True):
                text = text.replace(prefix + raw + '\n', prefix + numeric(raw, form) + '\n', 1)
            yield changed(case, f'numeric-{label}', text)
        for index, separator in enumerate(CIF_DELIMITERS[1:]):
            yield edit(
                case, f'separator-{index}', f'{wavelength} 1.054', f'{wavelength}{separator}1.054'
            )
        for index, eol in enumerate(LINE_ENDS[1:]):
            yield changed(case, f'line-ending-{index}', case.text.replace('\n', eol))
        for prefix, raw in slots[:2]:
            for variant in value_mutations(case, prefix, raw, '\n'):
                yield replace(
                    variant,
                    source=replace(
                        variant.source, name=variant.name + '-' + prefix.strip().removeprefix('_')
                    ),
                )
        yield edit(
            case,
            'duplicate-wavelength',
            f'{wavelength} 1.054',
            f'{wavelength} 1.054\n{wavelength.upper()} 1.054',
            refuse=True,
        )
        yield edit(
            case,
            'wavelength-loop',
            f'{wavelength} 1.054',
            f'loop_\n{wavelength} 1.054 1.013',
            refuse=True,
        )
        yield edit(
            case,
            'scalar-instead-of-vector',
            f'loop_\n{width}\n0.00252935\n0.002716717\n0.002312246\n',
            f'{width} 0.00252935\n',
            refuse=True,
        )
        yield edit(
            case,
            'empty-vector',
            f'{width}\n0.00252935\n0.002716717\n0.002312246\n',
            f'{width}\n',
            refuse=True,
        )
        yield edit(
            case,
            'unterminated-metadata',
            'data_shared\n',
            'data_shared\n_metadata.note\n;\n',
            refuse=True,
        )
        # Active asymmetry consumes the bounds, which are declared as scalars.
        active = replace(
            case,
            name=f'maud-{suffix}-range',
            text='data_shared\n'
            + banks.maud_device('shared', wavelength=1.054, active=True)
            + f'{low} 36\n{high} 84\n',
            expected=banks.maud_expected(1.054, active=True),
        )
        yield Specimen(active)
        for tag, raw, other in ((low, '36', '22'), (high, '84', '106')):
            yield edit(
                active,
                f'loop-{tag}',
                f'{tag} {raw}\n',
                f'loop_\n{tag}\n{raw}\n{other}\n',
                refuse=True,
            )
            yield edit(
                active,
                f'repeated-{tag}',
                f'{tag} {raw}\n',
                f'{tag} {raw}\n{tag} {other}\n',
                refuse=True,
            )


CASES = (
    *cif_variants(),
    *pdcif_variants(),
    *fullprof_variants(),
    *instprm_variants(),
    *instprm_tof_variants(),
    *legacy_gsas_variants(),
    *maud_variants(),
)
