"""Undetermined fitted uncertainties at the Python and report boundaries."""

import math

import edi
import pytest
from bs4 import BeautifulSoup

from tests.fixtures.rank_deficiency.project import materialize
from tests.integration.py.test_parameter_table_notation import cells, project
from tests.system.py.test_tutorial_display_tables import named_table


@pytest.mark.parametrize('surface', ['model', 'notebook', 'report'])
def test_undetermined_uncertainty_is_spelled_out(tmp_path, surface):
    loaded, parameter = project(tmp_path, 4.25, float('nan'), 'iucr_19')
    assert math.isnan(parameter.uncertainty), 'The display witness carries an undetermined s.u.'
    if surface == 'report':
        soup = BeautifulSoup(
            loaded.report.as_html(offline=False, excluded=['data', 'reflections']),
            'html.parser',
        )
        table = named_table(soup, ['2θ (deg)', 'intensity'])
        rows = [
            row
            for row in table.select('tbody tr')
            if row.find('td').get_text('', strip=True) == '10.011'
        ]
        assert len(rows) == 1, 'The report identifies the authored background point unambiguously'
        shown = rows[0].get_text(' ', strip=True)
    else:
        _, shown, _ = cells(loaded, surface)
    assert 'undetermined' in shown.casefold(), (
        'The parameter table and report explicitly name an undetermined fitted uncertainty'
    )


@pytest.mark.parametrize('case', ['zero', 'near'])
def test_staged_fit_holds_a_direction_with_undetermined_uncertainty(tmp_path, case):
    # The owner's determined-parameter rule is implemented by the staged-fit task.
    loaded = edi.Project.load(materialize(tmp_path / case, case))
    identifiers = [2] if case == 'zero' else [1, 2]
    subset = [f'experiment.background[{identifier}].coef' for identifier in identifiers]
    assert len(loaded.free_parameters) == len(subset), (
        'The hold witness starts with exactly its declared coefficient directions free'
    )
    report = loaded.fit_sequence(givens={'subset': subset})
    tried = {path for stage in report['stages'] for path in stage['tried']}
    assert set(subset) <= tried, 'The staged fit actually tries each undetermined direction'
    assert report['held'], 'A released direction with zero or missing s.u. must be held'
    assert set(subset) <= {row['path'] for row in report['held']}, (
        'The sequence records a hold for every released undetermined coefficient'
    )
    assert all(row['rule'] for row in report['held']), (
        'The sequence names the rule that holds its undetermined parameter'
    )
    assert not loaded.free_parameters, (
        'The closing fit must not reintroduce the undetermined parameters'
    )


@pytest.mark.parametrize(
    ('case', 'count', 'dropped'),
    [
        ('partial', 1, {'experiment.background[1].coef', 'experiment.background[3].coef'}),
        (
            'two_directions',
            2,
            {
                'experiment.background[1].coef',
                'experiment.background[2].coef',
                'experiment.background[3].coef',
            },
        ),
    ],
)
def test_analytic_null_space_counts_and_marks_only_participating_columns(
    tmp_path, case, count, dropped
):
    loaded = edi.Project.load(materialize(tmp_path / case, case))
    result = loaded.analysis.fit()
    assert getattr(result, '_rank_deficiency', None) == count, (
        'The reported count equals the dimension of the analytic null space'
    )
    assert set(getattr(result, '_undetermined_columns', [])) == dropped, (
        'Only columns participating in the analytic null space are named undetermined'
    )
    assert {name for name, su in result.uncertainty.items() if math.isnan(su)} == dropped, (
        'An identifiable coefficient retains its finite s.u. beside dropped directions'
    )
    if case == 'partial':
        assert result.values['experiment.background[2].coef'] == pytest.approx(2, abs=1e-7), (
            'The identifiable odd coefficient retains its closed-form least-squares value'
        )
        assert math.isfinite(result.uncertainty['experiment.background[2].coef']), (
            'The identifiable coefficient has a finite uncertainty'
        )
        assert result.uncertainty['experiment.background[2].coef'] > 0, (
            'Nonzero residual noise gives the identifiable coefficient a positive uncertainty'
        )
