# SPDX-License-Identifier: BSD-3-Clause
"""Given Pawley intensities stay as they are when a fit brings more reflections into the range."""

import edi
import pytest

from tests.fixtures.assistant_sequence.held_intensities import project_files
from tests.fixtures.assistant_sequence.sequence_rule_projects import plain_fit, write_files


def _load(folder, variant):
    write_files(folder / variant, project_files(variant))
    return edi.Project.load(str(folder / variant)), folder / variant


def _given(experiment):
    return {
        (row.index_h, row.index_k, row.index_l): row.f_squared
        for row in experiment.extracted_intensities
    }


def _free_marks(project):
    return [row.free for row in project.parameters if row.name == 'f_squared']


def _fitted_names(project):
    return sorted(row.name for row in project.free_parameters)


def test_reflections_a_fit_brings_in_are_held_with_the_given_ones(tmp_path):
    # Free, they would keep the scale from being fitted, and the correlations would be empty.
    project, folder = _load(tmp_path, 'held')
    bank = project.experiments['lab']
    given = _given(bank)
    assert not any(_free_marks(project)), 'Every intensity is held before the fit'
    fitted = plain_fit(project, folder)

    after = _given(bank)
    assert after.items() > given.items(), (
        'The wider peaks bring reflections in, and the given intensities keep their values'
    )
    assert not any(_free_marks(project)), 'Every intensity is held after the fit'
    assert _fitted_names(project) == ['broad_gauss_w', 'scale'], 'The scale is still fitted'
    assert all(row.uncertainty for row in project.free_parameters), 'Both have an uncertainty'
    assert fitted.correlations, 'The fit reports how the scale and the width correlate'


def test_a_second_fit_and_a_saved_copy_keep_the_given_intensities(tmp_path):
    project, folder = _load(tmp_path, 'held')
    bank = project.experiments['lab']
    given = _given(bank)
    plain_fit(project, folder)
    plain_fit(project, folder)

    after = _given(bank)
    assert {indices: after[indices] for indices in given} == given, (
        'A second fit does not change the given intensities'
    )
    assert _fitted_names(project) == ['broad_gauss_w', 'scale'], (
        'The second fit still fits the scale'
    )
    project.save_as(str(tmp_path / 'saved'))
    saved = edi.Project.load(str(tmp_path / 'saved'))
    assert _given(saved.experiments['lab']) == pytest.approx(after, rel=1e-5), (
        'The saved copy has the same intensities to the digits of the file'
    )
    assert _free_marks(saved) == _free_marks(project), 'The saved copy holds the same ones'
    assert _fitted_names(saved) == _fitted_names(project), 'The saved copy fits the same values'


def test_one_free_intensity_still_frees_them_all(tmp_path):
    project, folder = _load(tmp_path, 'one-free')
    n_given = len(project.experiments['lab'].extracted_intensities)
    plain_fit(project, folder)

    marks = _free_marks(project)
    assert len(marks) > n_given, 'The wider peaks bring reflections in'
    assert all(marks), 'With one intensity free, the fit frees the others and the new ones'


def test_a_joint_fit_holds_new_reflections_in_each_dataset(tmp_path):
    project, folder = _load(tmp_path, 'joint')
    given = {bank.name: _given(bank) for bank in project.experiments}
    fitted = plain_fit(project, folder)

    for bank in project.experiments:
        assert _given(bank).items() > given[bank.name].items(), (
            f'{bank.name} has new reflections, and its given intensities keep their values'
        )
    assert not any(_free_marks(project)), 'Every intensity is held in both datasets'
    assert _fitted_names(project) == ['broad_gauss_w'] * 2 + ['scale'] * 2, (
        'Both scales are still fitted'
    )
    assert fitted.correlations, 'The joint fit reports its correlations'
