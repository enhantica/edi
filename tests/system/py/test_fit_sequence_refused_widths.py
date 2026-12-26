# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit goes on when a width that earlier groups fitted is no number in an excluded region.

The widths of the pattern leave the excluded peaks without a width. That stops no fit, and no group
is lost for it.
"""

import edi
import pytest

from tests.fixtures.assistant_sequence.refused_widths import (
    DISPLACEMENT,
    FIRST_EXCLUDED,
    NO_WIDTH_BELOW,
    project_files,
)
from tests.fixtures.assistant_sequence.sequence_rule_projects import write_files

WIDTHS = {'broad_gauss_sigma_0', 'broad_gauss_sigma_1'}


def _load(folder, variant):
    """The project with nothing selected, as Auto fit starts."""
    write_files(folder / variant, project_files(variant))
    project = edi.Project.load(str(folder / variant))
    for parameter in list(project.free_parameters):
        parameter.free = False
    return project, folder / variant


def _displacements(report):
    rows = [row for row in report['stages'] if row['name'] == 'structure.displacements']
    assert rows and 'adp_iso' in _terms(rows[0]['tried']), 'The displacement has its group'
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


def test_widths_that_excluded_peaks_do_not_have_are_fitted_beside_the_displacement(tmp_path):
    project, _folder = _load(tmp_path, 'one-bank')
    report = project.fit_sequence()

    assert _displacements(report)['status'] in {'accepted', 'reduced'}, 'Its group is kept'
    fitted = {item['path'].rsplit('.', 1)[-1]: item for item in report['parameters']}
    assert fitted.keys() >= WIDTHS, 'Both widths are fitted'
    for name, truth in zip(sorted(WIDTHS), NO_WIDTH_BELOW, strict=True):
        assert abs(fitted[name]['value'] - truth) <= 3 * fitted[name]['su'], (
            'Each is the one the pattern was calculated with'
        )
    # The variance of a peak is sigma_1 d^2 + sigma_0.
    spacing = FIRST_EXCLUDED / project.experiments[0].instrument.calib_d_to_tof_linear.value
    variance = fitted['broad_gauss_sigma_1']['value'] * spacing**2
    assert variance + fitted['broad_gauss_sigma_0']['value'] < 0, (
        'The first excluded peaks have no width at the end'
    )
    assert fitted['adp_iso']['value'] == pytest.approx(DISPLACEMENT, abs=0.1), (
        'The displacement is the one the pattern was calculated with'
    )
    assert report['reduced_chi_square'] < 1.2, (
        'The pattern lies one standard deviation from the calculated one at every point'
    )


def test_a_group_that_leaves_one_bank_worse_is_undone_and_the_run_goes_on(tmp_path):
    # The two banks have different displacements and share one parameter for them.
    project, _folder = _load(tmp_path, 'two-displacements')
    report = project.fit_sequence()

    row = _displacements(report)
    assert row['status'] == 'undone', 'The group is undone'
    assert 'component_degraded:second' in row['reason'], 'Its row names the bank it made worse'
    assert report['status'] == 'completed', 'The run is not ended by that group'
    after = report['stages'][report['stages'].index(row) + 1 :]
    assert any(row['status'] in {'accepted', 'reduced'} for row in after), (
        'The run goes on, and a later fit is kept'
    )
    assert not [item for item in report['parameters'] if 'adp_iso' in item['path']], (
        'The displacement is not among the fitted parameters'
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

    assert seen['stop'], 'The displacement is fitted a second time'
    assert report['status'] == 'cancelled', 'Stop ends the run'
    project.save_as(str(tmp_path / 'after'))
    assert _contents(tmp_path / 'after') == before, 'The project is what it was before the run'
