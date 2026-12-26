# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit of every shipped example warns of an uncertain cell and keeps no term without a use.

Nothing is selected, as when a user opens a project and runs Auto fit. The plain fit is that of
the terms the example ships as free.
"""

import csv
import shutil

import edi
import pytest

from tests.fixtures.auto_fit_cell.examples import (
    EXAMPLES,
    cells_of,
    named,
    not_warned,
    profile_terms,
    uncertain_cells,
    without_use,
)

# Examples the catalogue lists as not to be fitted by tests: a scale-only check of a parameter set,
# or a profile of an earlier version.
NOT_FITTED = {
    'pd-neut-cwl_lab6-echidna_fcj-asymmetry',
    'pd-neut-cwl_pbso4_beba-asymmetry',
    'pd-neut-tof_fe_pseudo-voigt',
}
TABLE = EXAMPLES.parents[2] / 'tests/fixtures/auto_fit_rule/release-26.20.csv'
with TABLE.open(encoding='utf-8', newline='') as _file:
    FITTED = [
        row['example']
        for row in csv.DictReader(_file)
        if row['selection'] == 'nothing selected'
        and row['status'] in {'completed', 'handed_back'}
        and row['example'] not in NOT_FITTED
    ]


@pytest.mark.parametrize('example', FITTED)
def test_auto_fit_warns_of_an_uncertain_cell(tmp_path, example):
    shutil.copytree(EXAMPLES / example / 'project', tmp_path / 'plain')
    plain = edi.Project.load(str(tmp_path / 'plain'))
    assert plain.analysis.fit(verbosity='off').converged, 'The fit to compare with has an end'
    shutil.copytree(EXAMPLES / example / 'project', tmp_path / 'auto')
    auto = edi.Project.load(str(tmp_path / 'auto'))
    for parameter in auto.free_parameters:
        parameter.free = False
    report = auto.fit_sequence()
    assert not report['project_restored'], (
        f'Auto fit gives this example back, so its cell is not compared: {report["reason"]}'
    )
    terms = profile_terms(report)
    found = {
        'uncertain cell without a warning': not_warned(
            report, uncertain_cells(cells_of(plain), cells_of(auto))
        ),
        'fitted without a use': without_use(terms),
        'not named': [
            path for path, sure in terms.items() if sure < 2 and not named(report, path)
        ],
    }
    assert not any(found.values()), f'Auto fit leaves something unsaid: {found}'
