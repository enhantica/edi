"""Read the on-disk microstructure CIF loops independently of the project reader."""

import math
import re

import gemmi

from tests.fixtures.shape_freedom.generate import CATEGORIES

# ADR-0129 point 2: these computed readouts are written by Crysta. They are
# outside the shape inputs consumed when a project reopens.
SHAPE_READOUTS = {
    'crystallite_volume',
    'crystallite_diameter',
    'crystallite_larea_1',
    'crystallite_larea_2',
    'crystallite_larea_3',
    'crystallite_lvol_1',
    'crystallite_lvol_2',
    'crystallite_lvol_3',
}
LEGACY_CATEGORIES = {'sample_broadening', 'size_coefficient', 'strain_coefficient'}


def microstructure_loops(directory):
    """Return the model input loops and detect obsolete category names."""
    text = (directory / 'experiments/pattern.edi').read_text(encoding='utf-8')
    # Calculated phase components and their order use CIF 2.0 lists. Quote those non-model
    # cells for Gemmi's CIF 1.1 lexer so it can check the scalar microstructure loops.
    text = re.sub(r'(?<=\s)(\[[\w .+,-]+\])(?=\s|$)', r"'\1'", text)
    block = gemmi.cif.read_string(text).sole_block()
    result = {}
    for item in block:
        tags = item.loop.tags if item.loop else ([item.pair[0]] if item.pair else [])
        names = {tag[1:].split('.')[0] for tag in tags}
        for category in names & (set(CATEGORIES) | LEGACY_CATEGORIES):
            assert item.loop is not None and names == {category} and category not in result, (
                'Each microstructure category writes exactly one CIF loop of its own.'
            )
            keys = [tag.split('.', 1)[1] for tag in tags]
            result[category] = [
                dict(zip(keys, item.loop.values[start : start + len(keys)], strict=True))
                for start in range(0, len(item.loop.values), len(keys))
            ]
    if 'microstructure_shape' in result:
        result['microstructure_shape'] = [
            {key: token for key, token in row.items() if key not in SHAPE_READOUTS}
            for row in result['microstructure_shape']
        ]
    return result


def _cell(token):
    number = gemmi.cif.as_number(token)
    return (
        number
        if math.isfinite(number)
        else (token if token in {'.', '?'} else gemmi.cif.as_string(token))
    )


def _active_rows(rows):
    return {
        (row['structure_id'], row.get('basis_label')): {
            key: _cell(token) for key, token in row.items()
        }
        for row in rows
    }


def assert_written_model(directory, expected):
    actual = microstructure_loops(directory)
    assert actual.keys() == expected.keys(), (
        'Save emits only the applicable microstructure loops under their new names.'
    )
    for category, rows in expected.items():
        columns = set().union(*(row.keys() for row in rows))
        assert len(actual[category]) == len(rows) and all(
            row.keys() == columns for row in actual[category]
        ), 'Only model-owned rows and the union of their used columns are written.'
        filled = [{column: row.get(column, '.') for column in columns} for row in rows]
        assert _active_rows(actual[category]) == _active_rows(filled), (
            'Values follow their phase and basis label, and inapplicable cells are exactly dots.'
        )
