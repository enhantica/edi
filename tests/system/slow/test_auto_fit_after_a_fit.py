# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit of a fitted example ends as good as the fit before it.

The end may be higher by 4 times the reduced chi-square for each term it holds that the first fit
varied: the F ratio at which a held term counts as not needed (Hamilton, Acta Cryst. 18, 502,
1965).
"""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import pytest

from tools.testing.project_fixtures import fixture_project

ROOT = Path(__file__).resolve().parents[3]
AS_GOOD = 4
REPEAT = 1e-6
CASES = (
    'pd-neut-cwl_lbco-hrpt',
    'pd-neut-cwl_cosio-d20',
    'pd-neut-cwl_hs-hrpt',
    'pd-neut-tof_si-sepd',
    'pd-neut-tof_ceo2-pearl',
    'sc-neut-cwl_tb2ti2o7-heidi',
)


def take_back(case, folder):
    """Undo what a fit wrote into the folder; the open project keeps its values."""
    shutil.rmtree(folder)
    shutil.copytree(fixture_project(case), folder)


@pytest.mark.parametrize('case', CASES)
@pytest.mark.parametrize('first', ['plain', 'auto'])
def test_auto_fit_after_a_fit_is_as_good_as_that_fit(tmp_path, first, case):
    folder = tmp_path / 'project'
    shutil.copytree(fixture_project(case), folder)
    project = edi.Project.load(str(folder))
    marked = [parameter for parameter in project.parameters if parameter.free]
    if first == 'plain':
        fitted = project.analysis.fit(verbosity='off')
        terms = len(fitted.values)
        chi_square = fitted.reduced_chi_square
    else:
        report = project.fit_sequence()
        assert report['status'] == 'completed', 'The first Auto fit runs to its end'
        terms, chi_square = report['n_free'], report['reduced_chi_square']
    take_back(case, folder)
    for parameter in marked:
        parameter.free = True
    report = project.fit_sequence()
    before = chi_square * (report['n_points'] - terms)
    ended = report['weighted_sum_of_squares']
    fewer = max(terms - report['n_free'], 0)
    allowed = (
        before * (1 + REPEAT) + AS_GOOD * min(chi_square, ended / before * chi_square) * fewer
    )
    assert ended <= allowed, (
        f'The sum of squares was {before:.6g} and ends at {ended:.6g}; '
        f'{fewer} fewer terms allow {allowed:.6g}'
    )
