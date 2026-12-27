# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit ends no worse than the last published release could on every shipped example.

The table release-26.20.csv holds where Auto fit of the published 26.20 wheel ended on the same
project folders, both with the free marks each example ships and with nothing selected. The
release could end with a Lorentzian width, a displacement or a scale below zero, or with a peak
mixing outside 0 to 1. No specimen has such a value, so the table also holds the sum of squares of
the release's own end with these at their limits and the rest fitted again, and the terms fitted
there. That is the sum to compare with. Ho2BaNiO5 has two rows of another origin, which the column
physical_fit_by names: the end of the release fitted by the engine of today, and the release's own
end, because the fit with the mixing at its limit stopped far above it.
A new end may be higher by 4 times the reduced chi-square for each of these terms it does not fit:
the F ratio at which a held term counts as not needed (Hamilton, Acta Cryst. 18, 502, 1965).
After a release, make the table again with its published wheel and release_table.py beside it.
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
# The one end that is kept although the release reached less, with the sum of squares it ended at
# and the reason. It may get better, never worse. No other example gets a line here.
ACCEPTED = {
    ('pd-neut-cwl_lab6-11b-echidna_basic', 'nothing selected'): (
        27868.914735,
        'S/L and D/L are fitted as one number, since the pattern does not tell them apart.',
    ),
}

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
    for row in FITTED:
        reached = float(row['physical_sum_of_squares'])
        released = float(row['weighted_sum_of_squares'])
        assert row['physical_terms'], 'It names the terms fitted by the release'
        # Zero for a value costs up to 3 percent. In two Si patterns the refit found 0.1 percent
        # less than the release, with another Lorentzian width of the bank in place of that term.
        assert 0.998 < reached / released < 1.03, 'The possible end is the same fit, made possible'
    assert len(ACCEPTED) == 1 and all(reason for _, reason in ACCEPTED.values()), (
        'One end alone is kept above the release, and it says why'
    )
    assert ACCEPTED.keys() <= {(row['example'], row['selection']) for row in FITTED}, (
        'That example is compared'
    )


def unknown_names(folder, names):
    """Return whether Auto fit of the project refuses one of the names, before it fits anything."""
    project = edi.Project.load(str(folder))
    status = project.fit_sequence(givens={'fixed': names}, should_cancel=lambda: True)['status']
    assert status in {'refused', 'cancelled'}, 'It is stopped before the first fit'
    return status == 'refused'


def test_every_term_of_the_table_is_a_parameter_of_the_example_today(tmp_path):
    # A renamed term would count as not fitted and allow a higher end for nothing.
    for example in sorted({row['example'] for row in FITTED}):
        shutil.copytree(EXAMPLES / example / 'project', tmp_path / example)
    for row in FITTED:
        assert not unknown_names(tmp_path / row['example'], row['physical_terms'].split()), (
            f'{row["example"]}, {row["selection"]}: each term of the release has the same name now'
        )
    known, *_ = FITTED[0]['physical_terms'].split()
    assert unknown_names(tmp_path / FITTED[0]['example'], [known + '_renamed']), (
        'A name that no parameter has is refused'
    )


def kept_sum(project):
    """Return the weighted sum of squares of the patterns at the project's values."""
    project.calculate()
    return sum(
        ((measured - calculated) / uncertainty) ** 2
        for item in project.experiments
        for experiment in getattr(item, 'banks', (item,))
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
    points, terms = int(row['points']), set(row['physical_terms'].split())
    reached = float(row['physical_sum_of_squares'])
    if report['project_restored']:
        # The project keeps the values it had: that is where the user ends.
        ended, fewer = kept_sum(project), 0
    else:
        assert report['n_points'] == points, 'Both fits use the same points'
        ended = report['weighted_sum_of_squares']
        fewer = len(terms - {term['path'] for term in report['parameters']})
    unit = min(reached, ended) / (points - len(terms))
    allowed = reached * (1 + REPEAT) + AS_GOOD * unit * fewer
    if (row['example'], row['selection']) in ACCEPTED:
        allowed = ACCEPTED[row['example'], row['selection']][0] * (1 + REPEAT)
    assert ended <= allowed, (
        f'The sum of squares ends at {ended:.6g}, the release with possible values at '
        f'{reached:.6g}; {fewer} of its terms not fitted allow {allowed:.6g}'
    )


@pytest.mark.parametrize('example', ['pd-neut-tof_ferrite-austenite-beer'])
def test_no_width_the_pattern_needs_is_left_at_its_start(tmp_path, example):
    target = tmp_path / 'project'
    shutil.copytree(EXAMPLES / example / 'project', target)
    project = edi.Project.load(str(target))
    for parameter in project.free_parameters:
        parameter.free = False
    widths = [(term, term.value) for term in project.parameters if term.name.startswith('broad_')]
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'Auto fit has a result'
    ended = [
        (term, term.value, term.free)
        for term in project.parameters
        if not (term.user_constrained or term.symmetry_constrained)
    ]
    needed = {}
    for width, start in widths:
        if width.free or width.value != start:
            continue
        # A plain fit of the end with this one width more. The open project keeps its values when
        # its folder gets the shipped files back.
        shutil.rmtree(target)
        shutil.copytree(EXAMPLES / example / 'project', target)
        width.free = True
        result = project.analysis.fit(verbosity='off')
        freedom = report['n_points'] - len(project.free_parameters)
        gain = report['weighted_sum_of_squares'] / result.reduced_chi_square - freedom
        if gain > AS_GOOD and width.value > 2 * width.uncertainty:
            needed[f'{width.name}, {len(needed)}'] = (start, width.value, round(gain, 1))
        for term, value, free in ended:
            term.value, term.free = value, free
    assert not needed, f'A plain fit moves these from their start values, with this gain: {needed}'
