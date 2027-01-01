# SPDX-License-Identifier: BSD-3-Clause
"""Undo of a fit with shared parameters: every dataset and phase gets its start back.

The values from before the fit are the ones written in the project's files. A shared group has one
value (ADR 0116), so its members are equal before the fit, after it and after the Undo.
"""

import re

import edi
import numpy as np
import pytest

from tests.fixtures.shared_undo import project_files


def load(folder, name):
    for relative, data in project_files(name).items():
        path = folder / name / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    return edi.Project.load(str(folder / name))


def scales(project):
    """The iron scale of each dataset, with its uncertainty."""
    found = [project.experiments[name].linked_structures['iron'].scale for name in ('a', 'b')]
    return [(scale.value, scale.uncertainty or None) for scale in found]


def fit(project):
    """Fit, and check that the fit moved the shared scale of both datasets to one new value."""
    assert project.analysis.fit().success, 'The fit of two small patterns finishes'
    first, second = scales(project)
    assert first == second, 'A shared scale is one value with one uncertainty'
    assert first[0] > 2, 'The fit moves the scale from its start at 1'


def saved(project, folder):
    project.save_as(str(folder))
    return {
        path.relative_to(folder).as_posix(): path.read_bytes()
        for path in sorted(folder.rglob('*'))
        if path.is_file()
    }


@pytest.mark.parametrize(
    ('name', 'uncertainty'), [('scale', None), ('scale-with-uncertainty', 0.2)]
)
@pytest.mark.parametrize('opened_again', [False, True], ids=['at-once', 'opened-again'])
def test_undo_of_the_first_joint_fit(tmp_path, name, uncertainty, opened_again):
    project = load(tmp_path, name)
    fit(project)
    if opened_again:
        saved(project, tmp_path / 'fitted')
        project = edi.Project.load(str(tmp_path / 'fitted'))
    project._undo_fit()
    assert scales(project) == [(1, uncertainty)] * 2, (
        'Both datasets have the value and the uncertainty from before the fit'
    )


@pytest.mark.parametrize('fixed_in', ['a', 'b'])
def test_undo_after_the_shared_scale_was_fixed(tmp_path, fixed_in):
    project = load(tmp_path, 'scale')
    fit(project)
    project.experiments[fixed_in].linked_structures['iron'].scale.free = False
    project._undo_fit()
    assert scales(project) == [(1, None)] * 2, (
        'A scale fixed after the fit goes back to its start in both datasets'
    )


def test_undo_gives_a_constraint_the_start_of_the_copy_it_reads(tmp_path):
    project = load(tmp_path, 'scale-read-by-constraint')
    level = project.experiments['b'].background[0].intensity
    fit(project)
    assert level.value == pytest.approx(2 * scales(project)[1][0], rel=1e-12), (
        'The background point is twice the scale it reads'
    )
    project._undo_fit()
    assert scales(project) == [(1, None)] * 2, 'Both scales have their start back'
    assert (level.value, level.uncertainty or None) == (2, None), (
        'The background point is twice the start of the scale, without an uncertainty'
    )


def test_undo_calculates_both_patterns_from_the_start_values(tmp_path):
    def calculated(project):
        return [np.array(project.experiments[name].data.intensity_calc) for name in ('a', 'b')]

    project = load(tmp_path, 'scale')
    project.analysis.calculate()
    before = calculated(project)
    fit(project)
    for start, fitted in zip(before, calculated(project), strict=True):
        assert np.max(np.abs(fitted - start)) > 10, 'The fit changes the calculated pattern'
    project._undo_fit()
    for start, now in zip(before, calculated(project), strict=True):
        assert now == pytest.approx(start, rel=1e-12), (
            'The pattern after the Undo is the one calculated before the fit'
        )


def test_project_saved_after_undo_is_the_one_saved_before_the_fit(tmp_path):
    project = load(tmp_path, 'scale')
    project.analysis.calculate()
    before = saved(project, tmp_path / 'before')
    fit(project)
    fitted = saved(project, tmp_path / 'fitted')
    assert fitted['experiments/b.edi'] != before['experiments/b.edi'], 'The fit is in the files'
    project._undo_fit()
    after = saved(project, tmp_path / 'after')
    # The one line that every save writes anew. Undo keeps nothing of the fit in any other line.
    for files in (before, after):
        files['project.edi'], count = re.subn(
            rb'(?m)^_metadata\.last_modified .*\n', b'', files['project.edi']
        )
        assert count == 1, 'A project names the time it was saved once'
    # The tables of the last fit stay beside the project, which keeps no result that names them.
    for table in ('analysis/results.csv', 'analysis/results_experiments.csv'):
        assert table not in before, 'Nothing was fitted before'
        after.pop(table, None)
    assert list(after) == list(before), 'Undo leaves no other file of the fit'
    for name, text in before.items():
        assert after[name] == text, f'{name} is the file saved before the fit'


@pytest.mark.parametrize('switched_off', [None, 'iron', 'cube'])
def test_undo_gives_a_shared_size_back_after_a_fit_without_one_phase(tmp_path, switched_off):
    def sizes():
        rows = project.experiments['a'].microstructure
        return [rows[name].size_lorentz.value for name in ('iron', 'cube')]

    project = load(tmp_path, 'size')
    saved(project, tmp_path / 'fitted')  # a fit writes its results there, not into the start
    assert sizes() == [0.5, 0.5], 'Both phases start at the size written in the file'
    assert project.analysis.fit().success, 'The fit of both phases finishes'
    start = sizes()
    assert start[0] == start[1] != 0.5, 'The first fit gives both phases one new size'
    phases = project.experiments['a'].linked_structures
    if switched_off:
        phases[switched_off].enabled = False
        assert project.analysis.fit().success, 'The fit of the other phase finishes'
        phases[switched_off].enabled = True
        fitted = sizes()
        assert fitted[0] == fitted[1], 'The size stays shared while one phase is off'
        assert abs(fitted[0] - start[0]) > 0.1, 'The second fit moves the size'
    else:
        start = [0.5, 0.5]
    project._undo_fit()
    assert sizes() == start, 'Both phases have the size at which the fit undone began'
