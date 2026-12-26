# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit goes on when a width that earlier stages fitted is no number in an excluded region.

A stage that only frees the displacement then takes the whole fit out of the range where every
excluded peak has a width. It is fitted once more with the widths at their last kept values.
"""

import edi
import pytest

from tests.fixtures.assistant_sequence.refused_widths import DISPLACEMENT, project_files
from tests.fixtures.assistant_sequence.sequence_rule_projects import write_files

WIDTHS = {'broad_gauss_sigma_0', 'broad_gauss_sigma_1'}
NO_WIDTH = 'which is not a finite positive width'


def _load(folder, variant):
    """The project with nothing selected, as Auto fit starts."""
    write_files(folder / variant, project_files(variant))
    project = edi.Project.load(str(folder / variant))
    for parameter in list(project.free_parameters):
        parameter.free = False
    return project, folder / variant


def _displacement_stage(report):
    rows = [row for row in report['stages'] if row['name'] == 'adp']
    assert len(rows) == 1, 'The displacement has one stage'
    assert NO_WIDTH in rows[0]['reason'], 'Its row says that an excluded peak had no width'
    return rows[0]


def _terms(paths):
    return {path.rsplit('.', 1)[-1] for path in paths}


def _contents(folder):
    """The saved files without the line that says when they were saved."""
    return {
        path.relative_to(folder).as_posix(): [
            line for line in path.read_bytes().splitlines() if b'modified' not in line
        ]
        for path in folder.rglob('*')
        if path.is_file()
    }


def test_the_displacement_is_fitted_with_the_widths_held(tmp_path):
    project, _folder = _load(tmp_path, 'one-bank')
    report = project.fit_sequence()

    row = _displacement_stage(report)
    assert row['status'] == 'reduced', 'The stage is kept without the widths'
    assert _terms(row['retry_removed']) == WIDTHS, 'Its row names the widths it held'
    fitted = {item['path'].rsplit('.', 1)[-1]: item for item in report['parameters']}
    assert fitted['adp_iso']['value'] == pytest.approx(DISPLACEMENT, abs=0.1), (
        'The displacement is the one the pattern was calculated with'
    )
    assert report['reduced_chi_square'] < 1.2, (
        'The pattern lies one standard deviation from the calculated one at every point'
    )


def test_a_stage_that_leaves_one_bank_worse_is_undone_and_the_run_goes_on(tmp_path):
    # The two banks have different displacements and share one parameter for them.
    project, _folder = _load(tmp_path, 'two-displacements')
    report = project.fit_sequence()

    row = _displacement_stage(report)
    assert row['status'] == 'undone', 'The stage is undone'
    assert 'component_degraded:second' in row['reason'], (
        'Its row also says that the second fit, with the widths held, made one bank worse'
    )
    assert report['status'] == 'completed', 'The run is not ended by that stage'
    after = [row for row in report['terminal_trials'] if row['name'] == 'plateau']
    assert [row['status'] for row in after] == ['accepted'], (
        'The run goes on: its closing fit follows and is kept'
    )
    assert not [item for item in report['parameters'] if 'adp_iso' in item['path']], (
        'The displacement is not among the fitted parameters'
    )


def test_a_stage_may_rise_by_what_its_undetermined_term_was_worth(tmp_path):
    """The F-test allows 4 times the reduced chi-square for each term held as undetermined."""
    project, _folder = _load(tmp_path, 'two-displacements')
    report = project.fit_sequence()

    base = 'experiments[second].instrument_profile.broad_gauss_sigma_0'
    rows = [row for row in report['stages'] if row['name'] == 'profile' and base in row['tried']]
    assert len(rows) == 1, 'The peak widths of the second pattern have one stage'
    before, after = rows[0]['chi_square_before'], rows[0]['chi_square_after']
    assert after > before, 'It ends above the sum it started from'
    assert rows[0]['status'] == 'reduced' and base in rows[0]['reason'], (
        'It is kept without the constant width, which the data do not tell'
    )
    # It fits no fewer parameters than the fit before, so its sum rose by no more than this.
    assert (after - before) * report['n_points'] < 4 * after, (
        'Its rise is what that one term was worth'
    )


def test_stop_during_the_second_fit_leaves_the_project_as_it_was(tmp_path):
    project, _folder = _load(tmp_path, 'one-bank')
    project.save_as(str(tmp_path / 'before'))
    before = _contents(tmp_path / 'before')
    seen = {'low': False, 'stop': False}

    def follow(record):
        # Only a fit with the displacement comes down to about 1; the others stay near 7.
        low = record.reduced_chi_square < 2
        if low and seen['low'] and record.iteration == 1:
            seen['stop'] = True
        seen['low'] = seen['low'] or low

    report = project.fit_sequence(on_iteration=follow, should_cancel=lambda: seen['stop'])

    assert seen['stop'], 'The refused stage is fitted a second time'
    assert report['status'] == 'cancelled', 'Stop ends the run'
    project.save_as(str(tmp_path / 'after'))
    assert _contents(tmp_path / 'after') == before, 'The project is what it was before the run'
