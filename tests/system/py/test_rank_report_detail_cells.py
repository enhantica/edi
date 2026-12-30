"""Detailed report cells show fitted uncertainty for each parameter family."""

import json
import math

import edi
import pytest

from tests.fixtures.rank_deficiency.detail_projects import materialize


@pytest.mark.parametrize(
    ('category', 'path', 'row_key', 'column'),
    [
        ('instrument', 'experiment.instrument.calib_twotheta_offset', '2θ offset', None),
        ('absorption', 'experiment.absorption.mu_r', 'μR', None),
        ('extinction', 'experiment.extinction.domain_radius', 'Domain radius', None),
        ('peak_profile', 'experiment.peak_profile.mixing_eta_0', 'Eta0', None),
        ('instrument_profile', 'experiment.instrument_profile.broad_gauss_w', 'W', None),
        ('microstructure', 'experiment.microstructure[structure].size_gauss', 'size G', 2),
        (
            'microstructure_shape',
            'experiment.microstructure_shape[structure].length_1',
            'L₁ (nm)',
            2,
        ),
        (
            'microstructure_size_coefficient',
            'experiment.microstructure_size_coefficient[structure].K00',
            'K00',
            2,
        ),
        (
            'microstructure_strain_coefficient',
            'experiment.microstructure_strain_coefficient[structure].S400',
            'S400',
            2,
        ),
        ('cell', 'structure.cell.length_a', 'a', None),
        ('atom_site', 'structure.atom_sites[La].occupancy', 'La', 6),
        ('atom_site_aniso', 'structure.atom_site_aniso[La].adp_11', 'La', 1),
    ],
    ids=[
        'instrument',
        'absorption',
        'extinction',
        'peak',
        'profile',
        'broadening',
        'shape',
        'size-coefficient',
        'strain-coefficient',
        'cell',
        'atom',
        'tensor',
    ],
)
def test_detail_cell_labels_a_dropped_fitted_direction(tmp_path, category, path, row_key, column):
    project = edi.Project.load(materialize(tmp_path / category, category))
    result = project.analysis.fit()
    assert path in result._undetermined_columns, (
        'The real fit names this analytically unobservable parameter'
    )
    assert math.isnan(result.uncertainty[path]), (
        'The field is undetermined before the report renders it'
    )
    model = json.loads(project.report.model(excluded=['data', 'reflections']).to_json())
    coefficient_types = {
        'microstructure_size_coefficient': ('size', 'Å⁻¹'),
        'microstructure_strain_coefficient': ('strain', 'Å⁻⁴'),
    }
    detail_key = row_key
    if category in coefficient_types:
        family, unit = coefficient_types[category]
        [parameter] = [
            row
            for row in model['parameters']
            if row['category'] == category and row['unique_name'].endswith(f'.{row_key}.value')
        ]
        assert parameter['label'] == row_key, 'The saved report row uses the coefficient basis'
        assert parameter['units'] == unit, 'The structured coefficient has its plain basis unit'
        detail_key = f'{row_key} ({unit})'
        expected = f'phase structure {family} {row_key}.'
        assert any(note.startswith(expected) for note in model['rank_notes']), (
            'The rank note identifies the phase, coefficient family and basis'
        )
    section = (
        'structures' if category in {'cell', 'atom_site', 'atom_site_aniso'} else 'experiments'
    )
    group = next(group for group in model[section][0]['categories'] if group['id'] == category)
    if column is None:
        [shown] = [row['text'] for row in group['rows'] if row['label'] == detail_key]
    else:
        key_column = 1 if category.startswith('microstructure') else 0
        [shown] = [row[column] for row in group['table']['rows'] if row[key_column] == detail_key]
    assert 'undetermined' in shown.casefold(), (
        f'The {category} detail cell must name its fitted undetermined uncertainty (saw {shown!r})'
    )


def test_report_shows_all_three_caglioti_null_participants(tmp_path):
    project = edi.Project.load(materialize(tmp_path / 'cosio-profile', 'cosio-profile'))
    result = project.analysis.fit()
    paths = {
        'experiment.instrument_profile.broad_gauss_u',
        'experiment.instrument_profile.broad_gauss_w',
        'experiment.microstructure[cosio].size_gauss',
    }
    assert result._rank_deficiency == 1, 'The measured U, W and Gs profile has one null direction'
    assert set(result._undetermined_columns) == paths, (
        'sec²(theta) = 1 + tan²(theta) makes all three fitted coefficients participate'
    )
    model = json.loads(project.report.model(excluded=['data', 'reflections']).to_json())
    categories = {group['id']: group for group in model['experiments'][0]['categories']}
    profile = {row['label']: row['text'] for row in categories['instrument_profile']['rows']}
    [size] = [
        row[2]
        for row in categories['microstructure']['table']['rows']
        if row[:2] == ['cosio', 'size G']
    ]
    assert all('undetermined' in cell.casefold() for cell in (profile['U'], profile['W'], size)), (
        'The measured profile explains the undetermined U, W and Gs in their own report cells'
    )
