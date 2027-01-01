# SPDX-License-Identifier: BSD-3-Clause
"""Given Pawley intensities stay as they are when a fit brings more reflections into the range."""

import re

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


def _written(folder):
    """The intensity of each reflection as the saved file spells it."""
    (file,) = (folder / 'experiments').glob('*.edi')
    found = re.search(
        r'(?m)^loop_\n((?:_extracted_intensity\.\w+\n)+)((?:(?!_|loop_|\n).+\n?)+)',
        file.read_text(),
    )
    tags = [tag.split('.')[1] for tag in found[1].split()]
    rows = [dict(zip(tags, row.split(), strict=True)) for row in found[2].splitlines()]
    return {tuple(int(row[f'index_{axis}']) for axis in 'hkl'): row['f_squared'] for row in rows}


def test_a_held_intensity_a_fit_adds_is_saved_with_its_digits(tmp_path):
    project, folder = _load(tmp_path, 'held')
    bank = project.experiments['lab']
    given = _given(bank)
    plain_fit(project, folder)
    added = {indices: value for indices, value in _given(bank).items() if indices not in given}
    assert added, 'The wider peaks bring reflections in'
    project.save_as(str(tmp_path / 'saved'))
    written = _written(tmp_path / 'saved')
    assert not any('(' in written[indices] for indices in added), (
        f'Nobody fitted these intensities, so they have no uncertainty and are not free: {written}'
    )
    assert {indices: float(written[indices]) for indices in added} == {
        indices: float(f'{value:.6g}') for indices, value in added.items()
    }, 'A value no fit determined keeps its six digits'


def test_a_fitted_intensity_is_saved_with_its_uncertainty(tmp_path):
    project, folder = _load(tmp_path, 'one-free')
    plain_fit(project, folder)
    project.save_as(str(tmp_path / 'saved'))
    written = _written(tmp_path / 'saved')
    known = {
        indices: text for indices, text in written.items() if re.fullmatch(r'\S+\(\d+\)', text)
    }
    assert known, f'The fit gave uncertainties: {written}'
    kept = _given(project.experiments['lab'])
    for indices, text in known.items():
        value, digits = text.rstrip(')').split('(')
        unit = 10.0 ** -len(value.partition('.')[2])
        assert float(value) == pytest.approx(kept[indices], abs=unit * 0.51), (
            'The value is written to the digits of its uncertainty'
        )
        assert int(digits) > 0, 'The uncertainty is written beside it'
