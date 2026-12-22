"""Undetermined fitted uncertainties at the Python and report boundaries."""

import math
import re

import edi
import gemmi
import pytest
from bs4 import BeautifulSoup

from tests.fixtures.rank_deficiency.project import materialize
from tests.integration.py.test_dictionary_cif_contract import save_cif
from tests.integration.py.test_parameter_table_notation import cells, project
from tests.system.py.test_tutorial_display_tables import named_table

COEFFICIENT_PATHS = {'experiment.background[1].coef', 'experiment.background[2].coef'}


def test_published_cif_keeps_values_without_finite_errors_for_dropped_columns(tmp_path):
    loaded = edi.Project.load(materialize(tmp_path / 'near', 'near'))
    loaded.analysis.fit()
    written = save_cif(loaded, tmp_path / 'report.cif')
    document = gemmi.cif.read_file(str(written))
    tokens = [
        token for block in document for token in block.find_values('_pd_background.Chebyshev_coef')
    ]
    assert len(tokens) == 2, 'The published CIF contains both fitted polynomial coefficients'
    assert all(math.isfinite(gemmi.cif.as_number(token)) for token in tokens), (
        'An undetermined uncertainty does not discard the fitted coefficient value'
    )
    assert all(re.search(r'\([0-9]', token) is None for token in tokens), (
        'The published CIF must not attach a finite parenthesized error to a dropped column'
    )


@pytest.mark.parametrize('case', ['exact', 'near'])
def test_degenerate_fit_exposes_undetermined_uncertainties(tmp_path, case):
    loaded = edi.Project.load(materialize(tmp_path / case, case))
    result = loaded.analysis.fit()
    assert set(result.uncertainty) == COEFFICIENT_PATHS, (
        'The linear witness names both declared coefficient slots'
    )
    assert all(math.isnan(value) for value in result.uncertainty.values()), (
        'The consumer preserves undetermined uncertainty for both degenerate coefficients'
    )


@pytest.mark.parametrize('case', ['exact', 'near'])
def test_python_consumer_preserves_named_rank_diagnostics(tmp_path, case):
    loaded = edi.Project.load(materialize(tmp_path / case, case))
    result = loaded.analysis.fit()
    assert getattr(result, '_rank_deficiency', None) == 1, (
        'The consumer preserves the one analytically dropped direction'
    )
    assert set(getattr(result, '_undetermined_columns', [])) == COEFFICIENT_PATHS, (
        'The consumer names both declared coefficients participating in the dropped direction'
    )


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
