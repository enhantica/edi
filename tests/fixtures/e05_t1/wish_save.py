"""ADR-0142 projections for the FullProf WISH mode fields on native Save."""

import math

import pytest

from tests.fixtures.magnetic_pnma.reference import columns
from tests.fixtures.saved_spelling.reference import decode


def mode_matrix(tags):
    return {
        (row, column): float(value)
        for row, column, value in zip(
            tags['_iso_magneticmodematrix_row'],
            tags['_iso_magneticmodematrix_col'],
            tags['_iso_magneticmodematrix_value'],
            strict=True,
        )
    }


def mode_parameter(token):
    if '(' in token:
        value, uncertainty = decode(token)
        return value, uncertainty, True
    return float(token), None, False


def mode_values(original, written):
    for family in ('magnetic', 'displacive'):
        prefix = '_iso_' + family + 'mode_'
        for field in ('id', 'label', 'value'):
            tag = prefix + field
            assert written[tag] == original[tag], (
                f'WISH preserves each declared {family} amplitude, identifier and precision'
            )
        yield from (mode_parameter(token) for token in original[prefix + 'value'])


def project_mode_parameters(reference, project, source, saved, parameters):
    original = columns((source / 'structures/Ho2BaCuO5.edi').read_text())
    written = columns((saved / 'structures/Ho2BaCuO5.edi').read_text())
    stages, derived = reference[:2]
    positions = {id(parameter): index for index, parameter in enumerate(parameters)}
    structure = project.structures['Ho2BaCuO5']

    # Ho2O3 is cubic (Ia-3): a save writes its one length three times, whatever the file had.
    cube = project.structures['Ho2O3'].cell
    for stage in ('loaded', 'completed'):
        edge = stages[stage][positions[id(cube.length_a)]][0]
        for follower in (cube.length_b, cube.length_c):
            index = positions[id(follower)]
            stages[stage][index] = (edge, *stages[stage][index][1:])

    expected_modes = list(mode_values(original, written))
    amplitudes = [parameter for parameter in structure.parameters if parameter.name == 'value']
    assert len(amplitudes) == len(expected_modes), (
        'Every declared WISH amplitude remains in the public model in declaration order'
    )
    for parameter, wanted in zip(amplitudes, expected_modes, strict=True):
        index = positions[id(parameter)]
        for stage in ('loaded', 'completed'):
            stages[stage][index] = wanted

    for site_id, axis, value in magnetic_components(
        original, written, (row.id for row in structure.atom_site_moment)
    ):
        component = getattr(structure.atom_site_moment[site_id], 'crystalaxis_' + axis)
        index = positions[id(component)]
        for stage in ('loaded', 'completed'):
            _, uncertainty, free = stages[stage][index]
            stages[stage][index] = value, uncertainty, free
        derived.add(index)


def magnetic_components(original, written, site_ids):
    before, after = mode_matrix(original), mode_matrix(written)
    assert after == pytest.approx(before, rel=0, abs=5e-6), (
        'The saved WISH magnetic basis preserves all matrix entries at its five-decimal precision'
    )
    for tag in (
        '_iso_magneticmodenorm_id',
        '_iso_magneticmodenorm_value',
        '_iso_deltamoment_id',
        '_iso_deltamoment_label',
        '_iso_moment_label',
        '_iso_moment_formula',
    ):
        assert written[tag] == original[tag], f'The saved WISH mode declarations retain {tag}'
    norms = dict(
        zip(
            original['_iso_magneticmodenorm_id'],
            map(float, original['_iso_magneticmodenorm_value']),
            strict=True,
        )
    )
    amplitudes_by_column = dict(
        zip(
            original['_iso_magneticmode_id'],
            (mode_parameter(token)[0] for token in original['_iso_magneticmode_value']),
            strict=True,
        )
    )
    rows = dict(
        zip(original['_iso_deltamoment_label'], original['_iso_deltamoment_id'], strict=True)
    )
    formulas = dict(
        zip(original['_iso_moment_label'], original['_iso_moment_formula'], strict=True)
    )
    lengths = {
        axis: mode_parameter(written[f'_cell.length_{length}'][0])[0]
        for axis, length in zip('xyz', 'abc', strict=True)
    }
    for site_id in site_ids:
        for axis in 'xyz':
            label = f'{site_id}_dm{axis}'
            assert formulas[f'{site_id}_m{axis}'] == '0 + ' + label, (
                'The WISH reference uses each declared component without an offset'
            )
            yield (
                site_id,
                axis,
                lengths[axis]
                * math.fsum(
                    coefficient * norms[column] * amplitudes_by_column[column]
                    for (row, column), coefficient in after.items()
                    if row == rows[label]
                ),
            )
