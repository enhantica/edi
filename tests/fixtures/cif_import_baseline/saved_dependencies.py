"""Numerical references for calculated fields of the single-entity reader."""

import math
import struct
from decimal import Decimal

from tests.fixtures.adp_site_symmetry.model import equivalent
from tests.fixtures.fittability.saved_field_rules import same_double, six_digits


def number(token):
    return float(token.partition('(')[0])


def weight_fractions(columns, values):
    # The reader fixture attaches crystallographically identical phases.
    if any('(' in token for token in values):
        return False
    scales = [number(token) for token in columns['_linked_structure_scale']]
    total = sum(scales)
    return total > 0 and all(
        math.isclose(number(token), scale / total, rel_tol=1e-12, abs_tol=0)
        for token, scale in zip(values, scales, strict=True)
    )


def background_fingerprint(columns):
    # The persisted generation fingerprint covers row names, positions and
    # numbers in order. Fit flags and uncertainties do not change that identity.
    ids = columns['_background_id']
    coordinates = columns.get('_background_position') or columns['_background_order']
    coefficients = columns.get('_background_intensity') or columns['_background_coef']
    state = 0xCBF29CE484222325
    for name, coordinate, coefficient in zip(ids, coordinates, coefficients, strict=True):
        label = name.strip("'").encode()
        record = struct.pack(
            '<' + 'Q' * (1 + len(label)) + 'dd',
            len(label),
            *label,
            number(coordinate),
            number(coefficient),
        )
        for byte in record:
            state = ((state ^ byte) * 0x100000001B3) & ((1 << 64) - 1)
    return f'{state if state > 1 else state + 2:016x}'


def equivalent_adp(columns, values):
    tensor_ids = columns.get('_atom_site_aniso_id', ())
    if not tensor_ids:
        return None
    metric = {
        'cell': [
            number(columns['_cell_' + field][0])
            for field in (
                'length_a',
                'length_b',
                'length_c',
                'angle_alpha',
                'angle_beta',
                'angle_gamma',
            )
        ]
    }
    result = list(values)
    ids = columns['_atom_site_id']
    types = columns['_atom_site_adp_type']
    for tensor_index, site in enumerate(tensor_ids):
        site_index = ids.index(site)
        tensor = [
            number(columns['_atom_site_aniso_adp_' + axis][tensor_index])
            for axis in ('11', '22', '33', '12', '13', '23')
        ]
        calculated = equivalent(metric, types[site_index], tensor)
        result[site_index] = float(six_digits(Decimal(str(calculated))))
    return result


def follows_calculated_dependencies(field, expected, actual):
    old_values, new_values = expected[field], actual[field]
    if field == '_linked_structure_weight_fraction':
        return weight_fractions(expected, old_values) and weight_fractions(actual, new_values)
    if field == '_background_estimate_points_digest':
        return old_values == [background_fingerprint(expected)] and new_values == [
            background_fingerprint(actual)
        ]
    if field == '_atom_site_adp_iso':
        predicted_old = equivalent_adp(expected, old_values)
        predicted_new = equivalent_adp(actual, old_values)
        return (
            predicted_old is not None
            and predicted_new is not None
            and all(
                same_double(old, str(predicted)) and same_double(new, str(after))
                for old, predicted, new, after in zip(
                    old_values, predicted_old, new_values, predicted_new, strict=True
                )
            )
        )
    return False
