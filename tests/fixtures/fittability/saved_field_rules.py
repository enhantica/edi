"""Audit saved field transitions against their input and historical witness."""

from __future__ import annotations

import csv
import math
import re
from collections import Counter
from decimal import ROUND_HALF_UP, Decimal, localcontext
from typing import NamedTuple

import gemmi

VERSION = '_edi.schema_version'
FIXED = 'fixed-given'
UNITS = 'size-strain-units'
COMPUTED = 'computed-import-six-digits'
MARKER = 'units-marker'
UNEXPLAINED = 'no-rule'
NUMBER = re.compile(r'([+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?)(?:\((\d*)\))?')
SIZE = re.compile(r'(?:p|[yk][0-9][0-9a-z_-]*|b[0-9][0-9a-z_-]*)', re.IGNORECASE)
COEFFICIENT = re.compile(r'\.microstructure_(size|strain)_coefficient\.[^.]+\.([^.]+)\.value\b')


class Cell(NamedTuple):
    block: str
    field: str
    row: tuple[str, ...] = ()


class Difference(NamedTuple):
    cell: Cell
    before: str | None
    after: str | None
    given: str | None
    rule: str


def document(raw: bytes) -> dict[Cell, str]:
    text = raw.decode('utf-8-sig')
    if not text.lstrip().startswith('data_'):
        text = 'data_project\n' + text
    cells: dict[Cell, str] = {}
    occurrences: Counter[tuple[str, str]] = Counter()
    for block in gemmi.cif.read_string(text):
        for item in block:
            if item.pair is not None:
                key, value = item.pair
                entry = Cell(block.name, key.casefold())
                if entry in cells:
                    raise ValueError(f'Duplicate scalar {entry}')
                cells[entry] = value
            elif item.loop is not None:
                _read_loop(block.name, item.loop, cells, occurrences)
            else:
                raise ValueError(f'Unsupported CIF entry in {block.name}')
    return cells


def _read_loop(block: str, loop, cells, occurrences) -> None:
    tags = tuple(tag.casefold() for tag in loop.tags)
    category = tags[0].split('.', 1)[0]
    group = block, category
    occurrences[group] += 1
    keys = tuple(
        index
        for index, tag in enumerate(tags)
        if tag.rsplit('.', 1)[-1]
        in {
            'id',
            'structure_id',
            'basis_label',
            'atom_site_id',
            'file_path',
            'type_symbol',
            'label',
            'experiment_id',
        }
    )
    count = len(tags)
    values = loop.values
    for position in range(loop.length()):
        row = tuple(values[position * count : (position + 1) * count])
        label = tuple(f'{tags[index]}={row[index]}' for index in keys)
        row_id = (f'{category}/{occurrences[group]}/{position + 1}', *label)
        for tag, value in zip(tags, row, strict=True):
            cells[Cell(block, tag, row_id)] = value


def table(raw: bytes) -> dict[Cell, str]:
    reader = csv.DictReader(raw.decode('utf-8-sig').splitlines())
    if not reader.fieldnames or len(set(reader.fieldnames)) != len(reader.fieldnames):
        raise ValueError('Missing or duplicated result columns')
    cells = {}
    for index, row in enumerate(reader):
        if None in row or None in row.values():
            raise ValueError(f'Inconsistent result row {index + 2}')
        name = row.get('file_path', '') or row.get('point', '')
        for field, value in row.items():
            cells[Cell('csv', field, (str(index + 1), name))] = value
    return cells


def six_digits(value: Decimal) -> Decimal:
    step = Decimal(1).scaleb(value.adjusted() - 5)
    return value.quantize(step, rounding=ROUND_HALF_UP)


def _number(text: str | None):
    token = NUMBER.fullmatch(text or '')
    if token is None:
        return None
    magnitude = Decimal(token[1])
    digit = Decimal(1).scaleb(magnitude.as_tuple().exponent)
    uncertainty = token[2]
    su = Decimal(uncertainty) * digit if uncertainty else None
    return magnitude, su, uncertainty is not None, digit


def _unit_conversion(old, new, given, factor: Decimal) -> bool:
    if old is None or new is None or old[2] != new[2] or (old[1] is None) != (new[1] is None):
        return False

    if not old[2]:
        authored = _number(given) if given is not None else old
        if (
            authored is None
            or authored[2]
            or (old[0] != authored[0] and old[0] != six_digits(authored[0]))
        ):
            return False
        with localcontext() as context:
            context.prec = max(
                context.prec, len(authored[0].as_tuple().digits) + len(factor.as_tuple().digits)
            )
            converted = authored[0] * factor
        # The exact decimal product retains the authored precision, including
        # trailing zeros. For a plain integer the units place ends the spelling.
        place = converted.as_tuple().exponent
        if not converted or abs(converted) >= Decimal('1e-4'):
            place = min(place, 0)
        return new[0] == converted and new[3] == Decimal(1).scaleb(place)

    converted = old[0] * factor
    if abs(converted - new[0]) > new[3] / 2:
        return False
    # IUCr rounds a represented s.u. upward at its written last place.
    return old[1] is None or abs(old[1] * factor - new[1]) <= new[3]


def within_last_printed_digit(before: str, controlled: str) -> bool:
    """The printed precision of the old calculated value sets the absolute limit."""
    old = _number(before)
    observed = _number(controlled)
    return bool(_plain_pair(old, observed) and abs(observed[0] - old[0]) <= old[3])


def same_double(before: str, after: str) -> bool:
    """Compare a reader's binary64 values without treating a small change as equality."""
    old = _number(before)
    new = _number(after)
    if not _plain_pair(old, new):
        return before == after
    old_value, new_value = float(old[0]), float(new[0])
    return math.isfinite(old_value) and old_value == new_value


def unfitted_text(previous: str, given: str, saved: str) -> bool:
    """A free input with no uncertainty must preserve the authored token exactly."""
    old, source = _number(previous), _number(given)
    return bool(
        given == saved
        and old is not None
        and old[2]
        and old[1] is None
        and source is not None
        and source[2]
        and source[1] is None
        and (old[0] == source[0] or old[0] == six_digits(source[0]))
    )


def unit_factor(cell: Cell) -> Decimal | None:
    key = cell.field
    if key == '_refln.strain':
        return Decimal('1e-6')
    if key == '_microstructure_strain_coefficient.value':
        return Decimal('4e-12')
    if key == '_microstructure_size_coefficient.value' and any(
        item.startswith('_microstructure_size_coefficient.basis_label=')
        and SIZE.fullmatch(item.partition('=')[2])
        for item in cell.row[1:]
    ):
        return Decimal('1e-3')
    match = next(
        (match for label in (key, *cell.row[1:]) if (match := COEFFICIENT.search(label))),
        None,
    )
    if match is not None:
        if match[1] == 'strain':
            return Decimal('4e-12')
        if SIZE.fullmatch(match[2]):
            return Decimal('1e-3')
    return None


def _has_current_units(cells: dict[Cell, str], cell: Cell) -> bool:
    return (
        cells.get(Cell(cell.block, VERSION)) == '8'
        or cells.get(Cell(cell.block, VERSION, cell.row)) == '8'
    )


def _known_marker(cell: Cell, prior, current) -> bool:
    if cell.field != VERSION:
        return False
    version = current.get(cell)
    before = prior.get(cell)
    # The independent units fields are the witness for schema 8. The earlier
    # experiment envelope is schema 6, if the file had carried an older version.
    unit_fields = (entry for entry in current if entry.block == cell.block)
    if version == '6':
        return before in {'3', '4', '5'} and any(
            entry.field == '_experiment_type.sample_form' for entry in unit_fields
        )
    return (
        version == '8'
        and before in {None, '3', '4', '5', '6', '7'}
        and any(unit_factor(entry) is not None for entry in unit_fields)
    )


def _plain_pair(old, new) -> bool:
    return old is not None and new is not None and not old[2] and not new[2]


def compare(
    before: dict[Cell, str],
    after: dict[Cell, str],
    authored: dict[Cell, str],
    *,
    fixed: frozenset[Cell],
    computed: dict[Cell, Decimal] | None = None,
) -> list[Difference]:
    """Explain every change once. A missing, unexpected or ambiguous field is a finding."""
    differences = []
    computed = computed or {}
    for cell in sorted(before.keys() | after.keys()):
        old, new, given = before.get(cell), after.get(cell), authored.get(cell)
        if old == new:
            continue
        a, b = _number(old), _number(new)
        candidates = []
        factor = unit_factor(cell)
        changed_units = _has_current_units(after, cell) and not _has_current_units(before, cell)
        if changed_units and factor is not None and _unit_conversion(a, b, given, factor):
            candidates.append(UNITS)
        if not (factor is not None and changed_units) and _plain_pair(a, b):
            if cell in fixed and given == new and a[0] in {b[0], six_digits(b[0])}:
                candidates.append(FIXED)
            if cell in computed and cell not in fixed and b[0] == six_digits(computed[cell]):
                candidates.append(COMPUTED)
        if _known_marker(cell, before, after):
            candidates.append(MARKER)
        rule = candidates[0] if len(candidates) == 1 else UNEXPLAINED
        differences.append(Difference(cell, old, new, given, rule))
    return differences
