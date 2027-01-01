"""Identify fixed numeric inputs by their declared field and row identity."""

import math
import re
from decimal import ROUND_HALF_UP, Decimal
from pathlib import Path

import gemmi

from tests.fixtures import experiment_blocks
from tests.fixtures.fittability import saved_field_rules
from tests.fixtures.project_categories.historical_bytes import units
from tests.fixtures.project_categories.profile_spelling import ARCHIVED_INSTRUMENT_FIELDS

PLAIN = re.compile(rb'[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?')
SCALAR = re.compile(rb'([^\s]+)([ \t]+)([^\s]+)([ \t]*\r?\n?)')
ROW_IDS = {
    'atom_site': ('id',),
    'atom_site_aniso': ('id',),
    'background': ('id',),
    'linked_structure': ('structure_id',),
    'preferred_orientation': ('structure_id',),
    'microstructure': ('structure_id',),
    'microstructure_size_coefficient': ('structure_id', 'basis_label'),
    'microstructure_strain_coefficient': ('structure_id', 'basis_label'),
}
FIELDS = {
    'atom_site': {'fract_x', 'fract_y', 'fract_z', 'occupancy', 'adp_iso'},
    'atom_site_aniso': {'adp_' + key for key in ('11', '22', '33', '12', '13', '23')},
    'background': {'coef', 'intensity'},
    'linked_structure': {'scale', 'extinction'},
    'preferred_orientation': {'march_r', 'march_random_fract'},
    'microstructure': {
        'size_gauss',
        'size_lorentz',
        'strain_gauss',
        'strain_lorentz',
        'size_mixing',
        'strain_mixing',
    },
    'microstructure_size_coefficient': {'value'},
    'microstructure_strain_coefficient': {'value'},
}
SCALARS = (
    'cell',
    'instrument',
    'instrument_profile',
    'peak_profile',
    'extinction',
    'absorption',
    'surface_roughness',
    'microstructure',
    'peak',
)


def tag_key(tag):
    return tag.decode().lower().replace('.', '_', 1)


def historical_key(key):
    if key.startswith('_instrument_profile_'):
        field = key.removeprefix('_instrument_profile_')
        return '_peak_' + ARCHIVED_INSTRUMENT_FIELDS.get(field, field)
    if key.startswith('_peak_profile_'):
        return '_peak_' + key.removeprefix('_peak_profile_')
    return key


def earlier_spelling(token):
    number = Decimal(token)
    quantum = Decimal(1).scaleb(number.copy_abs().adjusted() - 5)
    old = format(number.quantize(quantum, rounding=ROUND_HALF_UP), 'f')
    return old.rstrip('0').rstrip('.') if '.' in old else old


def field_tag(category, field):
    if category == 'instrument_profile':
        return (
            f'_{category}_{field}',
            '_peak_' + ARCHIVED_INSTRUMENT_FIELDS.get(field, field),
        )
    if category == 'peak_profile':
        return f'_{category}_{field}', f'_peak_{field}'
    return (f'_{category}_{field}',)


def row_fields(tags):
    for category, keys in ROW_IDS.items():
        ids = tuple(f'_{category}_{key}' for key in keys)
        if all(key in tags for key in ids):
            for field in FIELDS[category]:
                slot = f'_{category}_{field}'
                if slot in tags:
                    yield tags.index(slot), [tags.index(key) for key in ids], slot


def number_cells(data):
    """Yield the tokens of authored scalars and keyed loop cells."""
    _, fields, _, _ = units(data)
    for _, raw in fields:
        lines = raw.splitlines(keepends=True)
        if lines[0].strip() != b'loop_':
            match = SCALAR.fullmatch(lines[0])
            if match:
                key = tag_key(match[1])
                if any(key.startswith(f'_{category}_') for category in SCALARS):
                    yield key, (), match[3]
            continue
        tags = []
        for line in lines[1:]:
            tag = line.strip()
            if not tag.startswith(b'_'):
                break
            tags.append(tag_key(tag))
        columns = list(row_fields(tags))
        if not columns:
            continue
        for line in lines[len(tags) + 1 :]:
            row = line.split()
            if len(row) == len(tags):
                for position, ids, key in columns:
                    yield key, tuple(row[i].decode() for i in ids), row[position]


def fixed_tokens(data, *, loaded_background=False):
    """Only unadorned finite input numbers count as fixed given spellings."""
    if not loaded_background and re.search(rb'(?m)^_background_estimate\.mode\s+auto\b', data):
        excluded = '_background_'
    else:
        excluded = None
    result = {}
    repeated = set()
    for key, row, token in number_cells(data):
        if (excluded is not None and key.startswith(excluded)) or not PLAIN.fullmatch(token):
            continue
        cell = historical_key(key), row
        if cell in result:
            repeated.add(cell)
        result[cell] = token.decode()
    return {cell: token for cell, token in result.items() if cell not in repeated}


def authored_input_banks(source):
    banks = {}
    for folder in ('structures', 'experiments'):
        for file in sorted((source / folder).glob('*.edi')):
            data = file.read_bytes().lstrip()
            blocks = (
                experiment_blocks.unpack(data) if data.startswith(b'data_') else {file.stem: data}
            )
            for owner, block in blocks.items():
                banks.setdefault(owner.casefold(), {}).update(
                    fixed_tokens(block, loaded_background=True)
                    | unfitted_tokens(block, loaded_background=True)
                )
    return banks


def in_model_units(given, category, field, row, value):
    """Whether a given number is the model's value, also after the change of unit of ADR-0129."""
    if float(given) == value:
        return True
    labels = tuple(
        f'_{category}.{name}={part}'
        for name, part in zip(ROW_IDS.get(category, ()), row, strict=True)
    )
    factor = saved_field_rules.unit_factor(
        saved_field_rules.Cell('', f'_{category}.{field}', ('', *labels))
    )
    return factor is not None and math.isclose(float(given * factor), value, rel_tol=4e-16)


def model_authored_inputs(project, slots, values):
    """Map given fixed and never-fitted values to the owning model slots."""
    location = getattr(project, 'location', None)
    if not location or not Path(location).is_dir():
        return set()
    banks = authored_input_banks(Path(location))
    result = set()
    for path, index in slots.items():
        owner, category, *parts = path.split('.')
        field = parts[-1]
        tokens = banks.get(owner.casefold(), {})
        row = tuple(parts[:-1])
        token = next(
            (tokens[tag, row] for tag in field_tag(category, field) if (tag, row) in tokens),
            None,
        )
        value, uncertainty, free = values[index]
        if token is None or free != token.endswith('()'):
            continue
        if (
            (not free or uncertainty is None)
            and math.isfinite(value)
            and in_model_units(Decimal(token.removesuffix('()')), category, field, row, value)
        ):
            result.add(index)
    return result


def inferred_cell_angle(expected, key):
    if key not in {'_cell_angle_alpha', '_cell_angle_beta', '_cell_angle_gamma'}:
        return None
    symbol = expected.get('_space_group_name_h_m', [])
    if len(symbol) != 1:
        return None
    group = gemmi.find_spacegroup_by_name(gemmi.cif.as_string(symbol[0]))
    if group is None:
        return None
    system = group.crystal_system_str()
    if system == 'cubic' and expected.get(key) == ['90']:
        return '90'
    if system == 'hexagonal' and key == '_cell_angle_gamma':
        return '120'
    return None


def check_given_reader_value(tag, row, given, previous, pinned, actual):
    cell = saved_field_rules.Cell('reader', tag, row)
    differences = saved_field_rules.compare(
        {cell: previous}, {cell: actual}, {cell: given}, fixed=frozenset({cell})
    )
    assert [change.rule for change in differences] == [saved_field_rules.FIXED], (
        'The renewed reader pin follows the original fixed input rather than its old rounding'
    )
    assert actual == pinned, 'The saved fixed input matches the renewed spelling exactly'


def unfitted_tokens(source, *, loaded_background=False):
    unfitted = {}
    ambiguous = set()
    automatic = not loaded_background and re.search(
        rb'(?m)^_background_estimate\.mode\s+auto\b', source
    )
    for field, row, token in number_cells(source):
        if not token.endswith(b'()') or (automatic and field.startswith('_background_')):
            continue
        cell = historical_key(field), row
        if cell in unfitted:
            ambiguous.add(cell)
        unfitted[cell] = token.decode()
    for cell in ambiguous:
        unfitted.pop(cell)
    return unfitted


def project_reader_values(source, expected, actual, given_digit_transitions=None):
    """Update an older reader pin only at a fixed source cell with a matching old value."""
    authored = fixed_tokens(source, loaded_background=True)
    unfitted = unfitted_tokens(source, loaded_background=True)
    result = dict(expected)
    given_digit_transitions = given_digit_transitions or {}
    for tag, values in expected.items():
        key = historical_key(tag)
        if key == '_peak_cutoff_widths':
            continue  # The width count is an option, not a held fit parameter.
        angle = inferred_cell_angle(expected, key)
        if angle is not None:
            (observed,) = actual[tag]
            assert saved_field_rules.same_double(observed, angle), (
                'The space-group setting determines the angle'
            )
            continue
        category = next((name for name in ROW_IDS if tag.startswith(f'_{name}_')), None)
        if category and tag.removeprefix(f'_{category}_') not in FIELDS[category]:
            continue
        ids = tuple(f'_{category}_{field}' for field in ROW_IDS[category]) if category else ()
        if ids and not all(len(expected.get(field, ())) == len(values) for field in ids):
            continue
        if not ids and len(values) != 1:
            continue
        projected = list(values)
        for index, old in enumerate(values):
            row = tuple(expected[field][index] for field in ids)
            given = authored.get((key, row))
            free = unfitted.get((key, row))
            if free is not None and saved_field_rules.unfitted_text(old, free, free):
                assert len(actual.get(tag, ())) == len(values), 'The given field retains all rows'
                assert tuple(actual[field][index] for field in ids) == row, (
                    'The unfitted value stays with its original row'
                )
                assert saved_field_rules.unfitted_text(old, free, actual[tag][index]), (
                    f'{tag}: the unfitted value keeps its authored digits and Free marker'
                )
                projected[index] = free
                continue
            if tag in given_digit_transitions:
                assert len(actual.get(tag, ())) == len(values), 'The given field retains all rows'
                assert tuple(actual[field][index] for field in ids) == row, (
                    'The exact given pin remains in its authored row'
                )
                check_given_reader_value(
                    tag, row, given, given_digit_transitions[tag][index], old, actual[tag][index]
                )
                continue
            if given is None or given == old or earlier_spelling(given) != old:
                continue
            assert len(actual.get(tag, ())) == len(values), (
                'The given field retains all of its rows'
            )
            assert tuple(actual[field][index] for field in ids) == row, (
                'The fixed value stays with its original row identity'
            )
            assert actual[tag][index] == given, f'{tag}: the fixed value keeps its authored digits'
            projected[index] = given
        result[tag] = projected
    return result


def _rewind_row(line, replacements):
    for cell, before in sorted(replacements, key=lambda row: row[0].start(), reverse=True):
        line = line[: cell.start()] + before + line[cell.end() :]
    return line


def _rewind_unit(raw, transitions):
    lines = raw.splitlines(keepends=True)
    if lines[0].strip() != b'loop_':
        cell = SCALAR.fullmatch(lines[0])
        if cell:
            earlier = transitions.get((historical_key(tag_key(cell[1])), (), cell[3]))
            if earlier is not None:
                lines[0] = cell[1] + cell[2] + earlier + cell[4]
        return b''.join(lines)
    tags = []
    for line in lines[1:]:
        if not line.startswith(b'_'):
            break
        tags.append(tag_key(line.strip()))
    columns = list(row_fields(tags))
    if not columns:
        return raw
    for index in range(len(tags) + 1, len(lines)):
        tokens = list(re.finditer(rb'\S+', lines[index]))
        if len(tokens) != len(tags):
            continue
        replacements = []
        for position, ids, key in columns:
            row = tuple(tokens[i][0].decode() for i in ids)
            cell = tokens[position]
            earlier = transitions.get((historical_key(key), row, cell[0]))
            if earlier is not None:
                replacements.append((cell, earlier))
        lines[index] = _rewind_row(lines[index], replacements)
    return b''.join(lines)


def restore_frozen_spelling(saved, source):
    """Project exact authored tokens back to six digits for the immutable byte pin."""
    transitions = {}
    for (key, row), token in (fixed_tokens(source) | unfitted_tokens(source)).items():
        value = token.removesuffix('()')
        mark = '()' if value != token else ''
        earlier = earlier_spelling(value) + mark
        if earlier != token:
            transitions[key, row, token.encode()] = earlier.encode()
    if not transitions:
        return saved
    head, fields, blanks, tail = units(saved)
    return (
        head
        + b''.join(
            prefix + _rewind_unit(raw, transitions)
            for (_, raw), prefix in zip(fields, blanks, strict=True)
        )
        + tail
    )
