# SPDX-License-Identifier: BSD-3-Clause
"""A structure or experiment set into another project brings its setup, not the other fit."""

import shutil
from pathlib import Path

import edi

EXAMPLE = Path('tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project')


def test_setting_a_fitted_structure_and_experiment(tmp_path):
    # A fit saves its results into the project's folder.
    source = edi.Project.load(shutil.copytree(EXAMPLE, tmp_path / 'project'))
    for parameter in source.free_parameters:
        parameter.free = False
    scale = next(iter(source.experiment.linked_structures)).scale
    length = source.structure.cell.length_a
    scale.free = length.free = True
    before = scale.value
    source.fit()
    fitted = scale.value
    assert fitted != before, 'the fit moves the scale'
    assert scale.uncertainty > 0.0, 'the fit gives the scale an uncertainty'
    assert length.uncertainty > 0.0, 'the fit gives the cell length an uncertainty'

    target = edi.Project.load(str(EXAMPLE))
    target.structure = source.structure
    target.experiment = source.experiment
    taken = next(iter(target.experiment.linked_structures)).scale
    assert taken.value == fitted, 'the value of the scale comes along'
    assert taken.free, 'the Free mark comes along'
    assert not taken.uncertainty, 'no uncertainty of the other fit comes along'
    assert target.structure.cell.length_a.value == length.value, 'the cell length comes along'
    assert not target.structure.cell.length_a.uncertainty, (
        'the cell length brings no uncertainty of the other fit'
    )
    target._undo_fit()
    assert taken.value == fitted, 'no start value of the other fit is left to undo to'
    assert scale.uncertainty > 0.0, 'the source keeps its results'
