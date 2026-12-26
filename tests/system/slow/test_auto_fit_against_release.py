# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit ends no worse than in the last published release on every shipped example.

The table release-26.20.csv holds where Auto fit of the published 26.20 wheel ended on the same
project folders, both with the free marks each example ships and with nothing selected. A new end
may be higher by 4 times the reduced chi-square for each term it holds that the release fitted:
the F ratio at which a held term counts as not needed (Hamilton, Acta Cryst. 18, 502, 1965).
After a release, make the table again with its published wheel.
"""

from __future__ import annotations

import csv
import shutil
import time
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
EXAMPLES = ROOT / 'docs/user/cli'
TABLE = ROOT / 'tests/fixtures/auto_fit_rule/release-26.20.csv'
AS_GOOD = 4
# A repeated fit ends within this part of the same sum of squares.
REPEAT = 1e-4
# The slowest example took two and a half minutes in the release. One that needs ten has not ended.
SECONDS = 600
# An example that may end worse than the release, with the reason. None may be added without one.
ACCEPTED: dict[tuple[str, str], str] = {}

# Examples the catalogue lists as not to be fitted by tests: a scale-only check of a parameter set,
# or a profile of an earlier version.
NOT_FITTED = {
    'pd-neut-cwl_lab6-echidna_fcj-asymmetry',
    'pd-neut-cwl_pbso4_beba-asymmetry',
    'pd-neut-tof_fe_pseudo-voigt',
}

with TABLE.open(encoding='utf-8', newline='') as _file:
    ROWS = list(csv.DictReader(_file))
FITTED = [
    row
    for row in ROWS
    if row['status'] in {'completed', 'handed_back'} and row['example'] not in NOT_FITTED
]


def test_every_row_of_the_table_is_a_shipped_example():
    listed = {row['example'] for row in ROWS}
    assert all((EXAMPLES / name / 'project').is_dir() for name in listed), (
        'Every row of the table names a shipped example'
    )
    assert {row['selection'] for row in ROWS} == {'as shipped', 'nothing selected'}, (
        'Each example is compared both ways'
    )
    assert all(ACCEPTED.values()), 'An accepted difference has its reason beside it'


def kept_sum(project):
    """Return the weighted sum of squares of the patterns at the project's values."""
    project.calculate()
    return sum(
        ((measured - calculated) / uncertainty) ** 2
        for experiment in project.experiments
        for measured, calculated, uncertainty, status in zip(
            experiment.data.intensity_meas,
            experiment.data.intensity_calc,
            experiment.data.intensity_meas_su,
            experiment.data.calc_status,
            strict=True,
        )
        if status == 'incl'
    )


@pytest.mark.parametrize(
    'row', FITTED, ids=lambda r: f'{r["example"]}-{r["selection"].replace(" ", "-")}'
)
def test_auto_fit_ends_no_worse_than_the_release(tmp_path, row):
    target = tmp_path / 'project'
    shutil.copytree(EXAMPLES / row['example'] / 'project', target)
    project = edi.Project.load(str(target))
    if row['selection'] == 'nothing selected':
        # As the table was made: the intensities of a Pawley fit are cleared too.
        for parameter in project.free_parameters:
            parameter.free = False
    end = time.monotonic() + SECONDS
    report = project.fit_sequence(should_cancel=lambda: time.monotonic() > end)
    assert report['status'] != 'cancelled', f'Auto fit has not ended after {SECONDS} s'
    if row['status'] == 'completed':
        assert report['status'] == 'completed', (
            f'The release completed, now {report["status"]}: {report["reason"]}'
        )
    assert report['status'] in {'completed', 'handed_back'}, (
        f'The release kept a result, now {report["status"]}: {report["reason"]}'
    )
    points, terms = int(row['points']), int(row['free_terms'])
    released = float(row['weighted_sum_of_squares'])
    if report['project_restored']:
        # The project keeps the values it had: that is where the user ends.
        ended, fewer = kept_sum(project), 0
    else:
        assert report['n_points'] == points, 'Both fits use the same points'
        ended, fewer = report['weighted_sum_of_squares'], max(terms - report['n_free'], 0)
    unit = min(released, ended) / (points - terms)
    allowed = released * (1 + REPEAT) + AS_GOOD * unit * fewer
    if (row['example'], row['selection']) in ACCEPTED:
        return
    assert ended <= allowed, (
        f'The sum of squares ends at {ended:.6g}, the release at {released:.6g}; '
        f'{fewer} fewer terms allow {allowed:.6g}'
    )
