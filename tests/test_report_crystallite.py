# SPDX-License-Identifier: BSD-3-Clause
"""The report lists the sizes of a fitted crystallite shape."""

from __future__ import annotations

import html
import json
import re
import shutil
from pathlib import Path

import edi
import pytest

PROJECT = Path(__file__).parents[1] / 'tests/fixtures/projects/pd-neut-cwl_lamn-3t2/project'


def test_the_report_lists_the_sizes_along_each_axis(tmp_path: Path) -> None:
    # The ellipsoid stage of lesson 3.16.
    shutil.copytree(PROJECT, tmp_path / 'project')
    project = edi.Project.load(str(tmp_path / 'project'))
    experiment = project.experiments['pattern']
    broadening = experiment.microstructure['LaMnO3']
    broadening.size_lorentz = 0
    broadening.size_lorentz.free = False
    broadening.size_model = 'shape'
    shape = experiment.microstructure_shape['LaMnO3']
    shape.shape = 'ellipsoid'
    shape.length_1, shape.length_2, shape.length_3 = 50, 80, 120
    lengths = (shape.length_1, shape.length_2, shape.length_3)
    for length in lengths:
        length.free = True
    for coefficient in experiment.microstructure_strain_coefficients:
        coefficient.value.free = coefficient.basis_label == 'S040'
    project.analysis.fit()

    model = json.loads(project.report.model().to_json())
    (pattern,) = model['experiments']
    (shown,) = [item for item in pattern['categories'] if item['id'] == 'microstructure_shape']
    cells = {
        parameter: value
        for structure, parameter, value in shown['table']['rows']
        if structure == 'LaMnO3'
    }
    page = html.unescape(project.report.as_html(offline=False))
    for axis, length in enumerate(lengths, start=1):
        # Along an axis, an ellipsoid's columns are those of a sphere: 3/4 and 2/3 of its diameter.
        for name, share in (('LVol', 3 / 4), ('LArea', 2 / 3)):
            text = cells[f'{name} {axis} (nm)']
            value, su = re.fullmatch(r'([\d.]+)\((\d+)\)', text).groups()
            place = 10 ** -len(value.partition('.')[2])
            assert float(value) == pytest.approx(share * length.value, abs=place)
            assert int(su) * place == pytest.approx(share * length.uncertainty, abs=place)
            assert text in page
