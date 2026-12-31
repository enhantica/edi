# SPDX-License-Identifier: BSD-3-Clause
"""Saving writes a sample displacement or transparency only when the file or the user gave one."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import pytest

SOURCE = Path(__file__).parents[1] / 'tests/fixtures/projects/pd-neut-cwl_y2o3-spodi/project'
SHIFTS = ('calib_sample_displacement', 'calib_sample_transparency')


def _project(folder: Path, declared: str = '') -> edi.Project:
    shutil.copytree(SOURCE, folder)
    path = folder / 'experiments/spodi.edi'
    kept = [
        line
        for line in path.read_text().splitlines()
        if not line.startswith('_instrument.calib_sample_')
    ]
    at = next(
        i for i, line in enumerate(kept) if line.startswith('_instrument.calib_twotheta_offset')
    )
    path.write_text('\n'.join([*kept[: at + 1], *declared.splitlines(), *kept[at + 1 :]]) + '\n')
    return edi.Project.load(str(folder))


def _written(project: edi.Project, folder: Path) -> list[str]:
    project.save_as(str(folder))
    lines = (folder / 'experiments/spodi.edi').read_text().splitlines()
    return [line for line in lines if line.startswith('_instrument.calib_sample_')]


def test_a_shift_no_one_gave_is_a_fixed_zero_and_is_not_written(tmp_path: Path) -> None:
    project = _project(tmp_path / 'in')
    for name in SHIFTS:
        shift = getattr(project.experiments['spodi'].instrument, name)
        assert (shift.value, shift.free) == (0.0, False)
    assert _written(project, tmp_path / 'out') == []


@pytest.mark.parametrize('name', SHIFTS)
@pytest.mark.parametrize('change', [('value', 0.02), ('free', True)])
def test_a_shift_the_user_changed_is_written(
    tmp_path: Path, name: str, change: tuple[str, object]
) -> None:
    project = _project(tmp_path / 'in')
    setattr(getattr(project.experiments['spodi'].instrument, name), *change)
    (line,) = _written(project, tmp_path / 'out')
    assert line.split()[0] == f'_instrument.{name}'
    held = getattr(edi.Project.load(str(tmp_path / 'out')).experiments['spodi'].instrument, name)
    assert getattr(held, change[0]) == change[1]


@pytest.mark.parametrize('zero', ['0()', '0.0(10)'])
def test_a_zero_that_is_free_or_has_an_uncertainty_stays(tmp_path: Path, zero: str) -> None:
    lines = [f'_instrument.{name} {zero}' for name in SHIFTS]
    project = _project(tmp_path / 'in', '\n'.join(lines))
    assert _written(project, tmp_path / 'out') == lines, 'The file keeps what a fit uses or gave'


def test_a_plain_zero_says_the_same_as_no_line(tmp_path: Path) -> None:
    project = _project(tmp_path / 'in', '\n'.join(f'_instrument.{name} 0' for name in SHIFTS))
    assert _written(project, tmp_path / 'out') == [], 'The default, fixed, needs no line'
