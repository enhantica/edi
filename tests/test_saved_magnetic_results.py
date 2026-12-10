# SPDX-License-Identifier: BSD-3-Clause
"""A saved project with a magnetic structure keeps its calculated results."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import pytest

SOURCE = Path(__file__).parent / 'fixtures' / 'symmetry_mode_fitting' / 'crysta-spherical-fit'
EXPERIMENT = ('_data.intensity_calc', '_refln.f_squared_calc')
STRUCTURE = ('_space_group_symop.id', '_expanded_atom_site.id', '_geom_bond.id')


@pytest.mark.parametrize('calculate', [False, True])
def test_saves_keep_the_calculated_results(tmp_path: Path, *, calculate: bool) -> None:
    source = tmp_path / 'source'
    shutil.copytree(SOURCE, source)
    for number in (1, 2):
        project = edi.Project.load(str(source))
        if calculate:
            project.calculate()
        source = tmp_path / f'save-{number}'
        project.save_as(str(source))
        experiment = (source / 'experiments' / 'bank.edi').read_text(encoding='utf-8')
        structure = (source / 'structures' / 'cosio.edi').read_text(encoding='utf-8')
        assert [item for item in EXPERIMENT if item not in experiment] == [], number
        assert [item for item in STRUCTURE if item not in structure] == [], number
