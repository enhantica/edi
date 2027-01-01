"""Decimal oracle for ADR-0017's display length and preserved precision."""

import re
from decimal import ROUND_HALF_EVEN, Decimal

from tests.fixtures.report_units.iucr_reference import rounded_pair, rounded_token

VALUES = [
    0.0,
    0.000999,
    0.001,
    999.9,
    1000.0,
    -0.000999,
    -0.001,
    -999.9,
    -1000.0,
    0.000000000186515,
    7453675696.0,
]
SU_VALUES = VALUES[1:9]
POWERS = str.maketrans('⁰¹²³⁴⁵⁶⁷⁸⁹⁻⁺', '0123456789-+')


def shorter_form(number):
    plain = format(number, 'f')
    if not number:
        return plain
    power = number.copy_abs().adjusted()
    mantissa = format(number.scaleb(-power), 'f')
    exponent = str(power).translate(str.maketrans('0123456789-', '⁰¹²³⁴⁵⁶⁷⁸⁹⁻'))
    scientific = mantissa + '\u00d710' + exponent
    if abs(number) < 1:  # a fixed limit, whatever the lengths
        return scientific if abs(number) < Decimal('.0001') else plain
    return scientific if len(scientific) < len(plain) else plain


def parse(text):
    value = str(text).strip().replace('\u2212', '-').replace(' ', '').replace('\u202f', '')
    value = value.replace('\u00d710', 'e').replace('·10', 'e').translate(POWERS)
    match = re.fullmatch(r'([+-]?\d+(?:\.\d+)?)(?:[eE]([+-]?\d+))?', value)
    if not match:
        raise ValueError(
            'A parameter cell must contain one readable decimal or scientific number: '
            + repr(text)
        )
    return Decimal(match[1]), int(match[2]) if match[2] is not None else None


def expected_plain(value, decimal=None):
    if value == 0:
        return '0'
    number = Decimal(str(value))
    if not Decimal('.001') <= abs(number) < Decimal(1000):
        quantum = Decimal(1).scaleb(number.adjusted() - 2)
        number = number.quantize(quantum, rounding=ROUND_HALF_EVEN)
    else:
        number = Decimal(decimal) if decimal is not None else number.normalize()
    return shorter_form(number)


def expected_pair(value, su, rule):
    _, error = rounded_pair(value, su, rule)
    source = f'{value}({su})'.encode()
    token = rounded_token(re.fullmatch(rb'(.+)\((.+)\)', source), rule).decode()
    written = Decimal(token.split('(', 1)[0])
    return shorter_form(written), shorter_form(Decimal(str(error)))
