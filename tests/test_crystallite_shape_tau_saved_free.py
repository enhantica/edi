# SPDX-License-Identifier: BSD-3-Clause
"""A shape picked after a sphere keeps a size_tau its body admits, and a freed tau stays free."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import pytest

PROJECT = Path(__file__).parents[1] / 'tests/fixtures/projects/pd-neut-cwl_lamn-3t2/project'


@pytest.mark.parametrize('form', ['ellipsoid', 'cylinder', 'prism'])
def test_a_freed_size_tau_stays_free_after_a_reopen(tmp_path: Path, form: str) -> None:
    shutil.copytree(PROJECT, tmp_path / 'project')
    project = edi.Project.load(str(tmp_path / 'project'))
    experiment = project.experiments['pattern']
    broadening = experiment.microstructure['LaMnO3']
    # A purely Lorentzian size starts the shape as a sphere at tau 16/9, the sphere's largest.
    broadening.size_gauss = 0
    broadening.size_gauss.free = False
    broadening.size_lorentz = 0.5
    broadening.size_lorentz.free = False
    broadening.size_model = 'shape'
    shape = experiment.microstructure_shape['LaMnO3']
    assert shape.size_tau.value == pytest.approx(16 / 9)
    shape.shape = form
    # A cylinder's and a box prism's largest tau is below a sphere's (crysta's crystallite shapes).
    largest = {'ellipsoid': 16 / 9, 'cylinder': 1.468168702987, 'prism': 4 / 3}[form]
    assert 1 <= shape.size_tau.value <= largest
    shape.length_1.free = True
    shape.size_tau.free = True
    project.analysis.calculate()
    assert shape.size_tau.free
    project.save()

    reopened = edi.Project.load(str(tmp_path / 'project'))
    shape = reopened.experiments['pattern'].microstructure_shape['LaMnO3']
    assert shape.shape == form
    assert shape.length_1.free
    assert shape.size_tau.free
