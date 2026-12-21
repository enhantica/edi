"""Undetermined fitted uncertainties at the Python and report boundaries."""

import math

import edi
import pytest
from bs4 import BeautifulSoup

from tests.fixtures.rank_deficiency.project import materialize
from tests.integration.py.test_parameter_table_notation import cells, project


@pytest.mark.parametrize('case', ['exact', 'near'])
def test_degenerate_fit_exposes_undetermined_uncertainties(tmp_path, case):
    loaded = edi.Project.load(materialize(tmp_path, case))
    result = loaded.analysis.fit()
    assert len(result.uncertainty) == 2, 'The linear witness fits both declared coefficients'
    assert all(math.isnan(value) for value in result.uncertainty.values()), (
        'The consumer preserves undetermined uncertainty for both degenerate coefficients'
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
        shown = soup.get_text(' ', strip=True)
    else:
        _, shown, _ = cells(loaded, surface)
    assert 'undetermined' in shown.casefold(), (
        'The parameter table and report explicitly name an undetermined fitted uncertainty'
    )


def test_staged_fit_holds_a_direction_with_zero_uncertainty(tmp_path):
    # The owner's determined-parameter rule is implemented by the staged-fit task.
    loaded = edi.Project.load(materialize(tmp_path, 'zero'))
    report = loaded.fit_sequence()
    assert report['held'], 'A released direction with zero s.u. must be held by the sequence'
    assert all(row['rule'] for row in report['held']), (
        'The sequence names the rule that holds its undetermined parameter'
    )
    assert not loaded.free_parameters, (
        'The closing fit must not reintroduce the sole zero-derivative parameter'
    )
