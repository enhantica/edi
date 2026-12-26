# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit of a project with free Pawley intensities gives a result, and never one far worse.

A fit that varies such intensities can end a little above the sum of squares it started from. Auto
fit accepts that up to 2 percent above the lowest sum it has kept, the start included.
"""

import edi
import pytest

from tests.fixtures.assistant_sequence.free_intensities import project_files
from tests.fixtures.assistant_sequence.sequence_rule_projects import plain_fit, write_files

LIMIT = 1.02
# The sums are compared as reduced chi-squares: the stages differ by a few of the free parameters.
OTHER_PARAMETERS = 1.005
ROSE = 'The weighted sum of squares ended above the start'


def _auto_fit(folder, variant, fits):
    """Auto fit after so many ordinary fits; its report."""
    write_files(folder / variant, project_files(variant))
    project = edi.Project.load(str(folder / variant))
    for _ in range(fits):
        plain_fit(project, folder / variant)
    return project.fit_sequence()


def _kept(report):
    return [row for row in report['stages'] if row['status'] in {'accepted', 'reduced'}]


def _assert_ends_near_its_best(report):
    kept = _kept(report)
    assert kept, 'At least one stage is kept'
    best = min([kept[0]['chi_square_before'], *(row['chi_square_after'] for row in kept)])
    assert report['reduced_chi_square'] <= best * LIMIT * OTHER_PARAMETERS, (
        'The run ends at most 2 percent above the best state it had'
    )


def _assert_says_how_it_ended(report):
    rise = report.get('rise')
    # The reduced chi-square of the start is given with the degrees of freedom of the result.
    start = report['reduced_chi_square_start'] * report['degrees_of_freedom']
    rose = report['weighted_sum_of_squares'] > start * (1 + 1e-5)
    assert bool(rise) == rose, 'The report names a rise exactly when the sum rose'
    assert (ROSE in report['table']) == rose, 'The text says so too'
    if rise:
        assert rise['weighted_sum_of_squares'] == report['weighted_sum_of_squares'], (
            'The rise ends at the sum of the result'
        )
        ratio = rise['weighted_sum_of_squares'] / rise['weighted_sum_of_squares_start']
        assert 1 < ratio <= LIMIT, 'The sum ended above the start by at most 2 percent'


@pytest.mark.parametrize(
    ('variant', 'fits'),
    [
        ('26-34', 1),
        ('40-55-cell-widths', 1),
        ('40-55-cell-widths', 3),
        ('40-65-cell-widths', 0),
        ('42-48-cell-widths', 3),
    ],
)
def test_free_intensities_do_not_hand_the_project_back(tmp_path, variant, fits):
    report = _auto_fit(tmp_path, variant, fits)
    assert report['status'] == 'completed', 'Auto fit gives a result'
    assert not report['project_restored'], 'The project has that result'
    _assert_ends_near_its_best(report)
    _assert_says_how_it_ended(report)


def test_a_stage_beyond_the_limit_is_undone_and_the_later_ones_run(tmp_path):
    """The stages rise by about one percent each, which together is more than the limit."""
    report = _auto_fit(tmp_path, '40-55-cell-widths', 1)
    refused = [row for row in report['stages'] if row['reason'].startswith('objective_rose')]
    assert refused, 'A stage ends more than 2 percent above the lowest sum'
    assert all(row['status'] == 'undone' for row in refused), 'Such a stage is undone'
    later = report['stages'][report['stages'].index(refused[0]) + 1 :]
    assert later, 'The later groups have their turn'
    assert report['status'] == 'completed', 'The run is not handed back for small rises'
    # Every stage rises here, so the start is the lowest sum.
    assert report['rise'], 'The kept stages ended above the start'
    _assert_says_how_it_ended(report)
