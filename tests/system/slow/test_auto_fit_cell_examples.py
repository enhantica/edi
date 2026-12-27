# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit of shipped examples keeps useful shape terms and accounts for weak ones."""

import csv
import shutil

import edi
import pytest

from tests.fixtures.auto_fit_cell.examples import (
    EXAMPLES,
    named,
    profile_terms,
    without_use,
)

# Examples the catalogue lists as not to be fitted by tests: a scale-only check of a parameter set,
# or a profile of an earlier version.
NOT_FITTED = {
    'pd-neut-cwl_lab6-echidna_fcj-asymmetry',
    'pd-neut-cwl_pbso4_beba-asymmetry',
    'pd-neut-tof_fe_pseudo-voigt',
}
# With nothing selected Auto fit of this takes half an hour.
AS_SHIPPED = {'pd-neut-tof_ho2bacuo5-wish'}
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
def test_auto_fit_keeps_useful_profile_terms(tmp_path, example):
    shutil.copytree(EXAMPLES / example / 'project', tmp_path / 'auto')
    auto = edi.Project.load(str(tmp_path / 'auto'))
    if example not in AS_SHIPPED:
        for parameter in auto.free_parameters:
            parameter.free = False
    report = auto.fit_sequence()
    assert not report['project_restored'], (
        f'Auto fit keeps its result for {example}: {report["reason"]}'
    )
    terms = profile_terms(report)
    assert without_use(terms) == [], 'No optional shape term below one uncertainty is fitted'
    assert [path for path, sure in terms.items() if sure < 2 and not named(report, path)] == [], (
        'Each fitted shape term below two uncertainties is named'
    )
