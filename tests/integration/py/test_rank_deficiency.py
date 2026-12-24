"""Undetermined fitted uncertainties at the Python and report boundaries."""

import math

import edi
import pytest
from bs4 import BeautifulSoup

from tests.fixtures.rank_deficiency.lifecycles import background_state
from tests.fixtures.rank_deficiency.project import materialize
from tests.integration.py.test_parameter_table_notation import cells, project
from tests.system.py.test_tutorial_display_tables import named_table


@pytest.mark.parametrize('surface', ['model', 'notebook', 'report'])
def test_undetermined_uncertainty_is_spelled_out(tmp_path, surface):
    if surface == 'report':
        loaded = edi.Project.load(materialize(tmp_path / 'near', 'near'))
        fit = loaded.analysis.fit()
        assert set(fit.uncertainty) == {
            'experiment.background[1].coef',
            'experiment.background[2].coef',
        }, 'The analytic fit reports both polynomial coefficients'
        assert all(math.isnan(su) for su in fit.uncertainty.values()), (
            'The near-degenerate fit leaves both coefficient uncertainties undetermined'
        )
        soup = BeautifulSoup(
            loaded.report.as_html(offline=False, excluded=['data', 'reflections']),
            'html.parser',
        )
        table = named_table(soup, ['order', 'coefficient'])
        rows = [
            [cell.get_text(' ', strip=True) for cell in row.find_all('td', recursive=False)]
            for row in table.select('tbody tr')
        ]
        assert [row[:1] for row in rows] == [['0'], ['1']], (
            'The HTML report identifies both fitted polynomial orders'
        )
        assert all(len(row) == 2 and 'undetermined' in row[1].casefold() for row in rows), (
            'The HTML report labels both fitted coefficient uncertainties as undetermined: '
            + repr(rows)
        )
    else:
        loaded, parameter = project(tmp_path, 4.25, float('nan'), 'iucr_19')
        assert math.isnan(parameter.uncertainty), (
            'The display witness carries an undetermined s.u.'
        )
        _, shown, _ = cells(loaded, surface)
        assert 'undetermined' in shown.casefold(), (
            'The parameter table explicitly names an undetermined fitted uncertainty'
        )


@pytest.mark.parametrize('case', ['zero', 'near'])
def test_staged_fit_holds_a_direction_with_undetermined_uncertainty(tmp_path, case):
    loaded = edi.Project.load(materialize(tmp_path / case, case))
    starts = (
        [(4.0, 0.0, False), (1.0, None, True)]
        if case == 'zero'
        else [(4.0, None, True), (1.0, None, True)]
    )
    held = [
        {'path': f'experiment.background[{i}].coef', 'rule': 'undetermined', 'value': value}
        for i, (value, _, free) in enumerate(starts, 1)
        if free
    ]
    paths = [row['path'] for row in held]
    assert background_state(loaded) == starts, (
        'The project starts at the authored coefficient cells'
    )
    report = loaded.fit_sequence(givens={'subset': paths})
    stage = next(stage for stage in report['stages'] if stage['name'] == 'background')
    assert stage['tried'] == paths, (
        'The background trial tries exactly the authored free directions'
    )
    assert report['held'] == held and stage['retry_removed'] == paths, (
        'Each undetermined direction is held at its exact start'
    )
    assert (
        report['status'] == 'handed_back'
        and report['reason'] == 'no_remaining_subset'
        and report['project_restored']
        and report['trial']['scope'] == ['experiment']
        and not report['parameters']
        and not stage['accepted']
    ), 'Holding every direction hands back the project with a trial and no adopted fit'
    assert background_state(loaded) == starts, (
        'The hand-back preserves the original coefficient values, uncertainties and Free flags'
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
