"""A whole-series consumer associates each rank warning with its own uncertainty."""

import math
import re

import edi
import pytest

from tests.fixtures.rank_deficiency.selected_points import series

COEFFICIENTS = ('background[1].coef', 'background[2].coef')
ENGINE_LABELS = ('background[0]', 'background[1]')
POINT = re.compile(r'(?<!\w)p0(?!\w)')
TERMINAL = (math.sqrt(12 / (7 * 9)), math.sqrt((12 / 7) * (64 / 60)))


def check_numeric(names, uncertainties, labels):
    assert len(set(names)) == len(names) == len(labels), (
        'The reported series names each analytic null participant once'
    )
    for coefficient, terminal_su in zip(labels, TERMINAL, strict=True):
        matching = [name for name in names if coefficient in name]
        assert len(matching) == 1, 'Each fitted coefficient has exactly one deficient point'
        name = matching[0]
        assert POINT.search(name), 'The rank warning identifies the earlier near-singular point'
        assert name in uncertainties, 'The same qualified key has a numeric result entry'
        assert math.isnan(uncertainties[name]), (
            'The reported deficient coefficient has no finite s.u.'
        )
        assert any(
            coefficient in key
            and key not in names
            and math.isclose(value, terminal_su, rel_tol=1e-7)
            for key, value in uncertainties.items()
        ), 'The identifiable terminal coefficient keeps the closed-form standard uncertainty'


@pytest.mark.parametrize('surface', ['python', 'machine', 'text'])
def test_whole_series_points_and_numeric_uncertainties_agree(tmp_path, surface):
    project = edi.Project.load(series(tmp_path / 'series'))
    result = project.analysis.fit()
    assert result._rank_deficiency == 1, 'There is one dropped direction across these two points'
    if surface == 'python':
        check_numeric(result._undetermined_columns, result.uncertainty, COEFFICIENTS)
    elif surface == 'machine':
        record = dict(
            row.split('=', 1)
            for row in edi.machine_report(project, result, edi.VerbosityEnum.FULL).splitlines()
            if '=' in row
        )
        assert record['rank_deficiency'] == '1', 'The machine record carries the whole-series rank'
        uncertainties = {
            field.removeprefix('param.').removesuffix('.uncertainty'): (
                float(value) if value != '?' else math.nan
            )
            for field, value in record.items()
            if field.startswith('param.') and field.endswith('.uncertainty')
        }
        check_numeric(record['undetermined_columns'].split(','), uncertainties, ENGINE_LABELS)
    else:
        text = edi.parameter_table(result, project)
        rows = [row for row in text.splitlines() if 'background' in row and 'coef' in row]
        assert rows, 'The text output shows the actual fitted polynomial rows'
        warned = [row for row in rows if 'undetermined' in row.casefold()]
        assert len(warned) == 2, 'The table labels both unavailable point uncertainties'
        assert all(POINT.search(row) for row in warned), (
            'The warning rows identify the earlier point and preserve terminal errors'
        )
        for coefficient, terminal_su in zip(COEFFICIENTS, TERMINAL, strict=True):
            determined = [row for row in rows if coefficient in row and row not in warned]
            assert len(determined) == 1, (
                'The terminal point keeps its own determined coefficient row'
            )
            assert float(determined[0].split()[-1]) == pytest.approx(terminal_su, abs=0.07), (
                'The text table preserves the terminal standard uncertainty at display precision'
            )
