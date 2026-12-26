"""Undetermined fitted uncertainties at the Python and report boundaries."""

import json
import math

import edi
import pytest
from bs4 import BeautifulSoup

from tests.fixtures.rank_deficiency.lifecycles import background_state
from tests.fixtures.rank_deficiency.project import materialize
from tests.integration.py.test_parameter_table_notation import HEADERS
from tests.system.py.test_tutorial_display_tables import document, named_table


def table_rows(table):
    return [
        [cell.get_text(' ', strip=True) for cell in row.find_all('td', recursive=False)]
        for row in table.select('tbody tr')
    ]


@pytest.mark.parametrize('surface', ['model', 'notebook', 'report'])
def test_undetermined_uncertainty_is_spelled_out(tmp_path, surface):
    loaded = edi.Project.load(materialize(tmp_path / 'near', 'near'))
    fit = loaded.analysis.fit()
    assert set(fit.uncertainty) == {
        'experiment.background[1].coef',
        'experiment.background[2].coef',
    }, 'The analytic fit reports both polynomial coefficients'
    assert all(math.isnan(su) for su in fit.uncertainty.values()), (
        'The near-degenerate fit leaves both coefficient uncertainties undetermined'
    )
    if surface == 'report':
        soup = BeautifulSoup(
            loaded.report.as_html(offline=False, excluded=['data', 'reflections']),
            'html.parser',
        )
        rows = table_rows(named_table(soup, ['order', 'coefficient']))
        assert [row[0] for row in rows] == ['0', '1'], (
            'The HTML report identifies both fitted polynomial orders'
        )
        shown = [row[1:] for row in rows]
    elif surface == 'notebook':
        loaded.report.html_offline = False
        rows = table_rows(named_table(document(loaded.display.parameters.all()), HEADERS))
        shown = [
            [row[HEADERS.index('s.u.')]]
            for row in rows
            if row[1:3] + row[4:5] == ['experiment', 'background', 'coef']
        ]
    else:
        text = loaded.report.model(excluded=['data', 'reflections']).to_json()
        shown = [
            [row['su_cell']]
            for row in json.loads(text)['parameters']
            if row['unique_name'].startswith('experiment.background.')
        ]
    assert len(shown) == 2 and all(
        len(cells) == 1 and 'undetermined' in cells[0].casefold() for cells in shown
    ), f'The {surface} names both fitted coefficient uncertainties undetermined: {shown!r}'


@pytest.mark.parametrize('case', ['zero', 'near'])
def test_staged_fit_holds_a_direction_with_undetermined_uncertainty(tmp_path, case):
    loaded = edi.Project.load(materialize(tmp_path / case, case))
    starts = (
        [(4.0, None, False), (1.0, None, True)]
        if case == 'zero'
        else [(4.0, None, True), (1.0, None, True)]
    )
    # Of two coefficients alike no single one is to blame, so none is left to fit.
    rule = 'undetermined' if case == 'zero' else 'no_remaining_subset'
    held = [
        {'path': f'experiment.background[{i}].coef', 'rule': rule, 'value': value}
        for i, (value, _, free) in enumerate(starts, 1)
        if free
    ]
    paths = [row['path'] for row in held]
    assert background_state(loaded) == starts, (
        'The project starts at the authored coefficient cells'
    )
    report = loaded.fit_sequence(givens={'subset': paths})
    first, *groups = report['stages']
    assert first['name'] == 'first_fit' and all(
        stage['tried'] == paths for stage in report['stages']
    ), 'The first fit and every group try exactly the authored free directions'
    check = f'check_failed:undetermined:{paths[0]}' if case == 'zero' else 'missing_covariance'
    assert (first['status'], first['reason']) == ('undone', check), (
        'The first fit is undone because an uncertainty is undetermined'
    )
    assert groups and {(stage['status'], stage['reason']) for stage in groups} == {
        ('undone', 'no_remaining_subset')
    }, 'No group has a direction left that it could fit'
    assert report['held'] == held, 'Each undetermined direction is held at its exact start'
    assert (
        report['status'] == 'handed_back'
        and report['reason'] == check.removesuffix(f':{paths[0]}')
        and report['project_restored']
        and report['trial']['scope'] == ['experiment']
        and not report['parameters']
        and not any(stage['accepted'] for stage in report['stages'])
    ), 'Holding every direction hands back the project with a trial and no adopted fit'
    assert background_state(loaded) == starts, (
        'The hand-back preserves the original coefficient values, uncertainties and Free flags'
    )


@pytest.mark.parametrize(
    ('case', 'count', 'dropped'),
    [
        (
            'partial',
            1,
            {'experiment.background[1].coef', 'experiment.background[3].coef'},
        ),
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
