# SPDX-License-Identifier: BSD-3-Clause
"""Every calculation method needs a free parameter to fit; intensities are none (edi ADR-0114)."""

from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[1]
CLI = ROOT / 'tests/fixtures/projects'
METHODS = ['rietveld', 'le_bail', 'pawley']


def _held(name: str, target: Path, method: str) -> edi.Project:
    """A copy of an example with its structures under `method` and every parameter fixed."""
    shutil.copytree(CLI / name / 'project', target)
    project = edi.Project.load(str(target))
    for structure in project.structures:
        structure.calc_method = method
    for parameter in project.free_parameters:
        parameter.free = False
    assert not project.free_parameters
    return project


@pytest.mark.parametrize('method', METHODS)
@pytest.mark.parametrize(
    ('example', 'mode'),
    [
        ('pd-neut-cwl_lbco-hrpt', 'single'),
        ('pd-neut-xray-cwl_pbso4-d1a-lab', 'single'),
        ('pd-neut-xray-cwl_pbso4-d1a-lab', 'joint'),
        ('pd-neut-cwl_lbco-hrpt', 'independent'),
        ('pd-neut-cwl_cosio-d20_scan-3f', 'sequential'),
    ],
)
def test_a_fit_with_nothing_free_is_refused(tmp_path, example, mode, method):
    project = _held(example, tmp_path / 'project', method)
    project.fitting_mode = mode
    with pytest.raises(ValueError, match='no free parameters'):
        project.analysis.fit()
    assert not any(list(experiment.extracted_intensities) for experiment in project.experiments)


def test_free_pawley_rows_are_no_free_parameter(tmp_path):
    """The rows a Pawley fit leaves free do not start the next one."""
    project = _held('pd-xray-cwl_pbso4-lab_pawley', tmp_path / 'project', 'pawley')
    project.structures['pbso4'].cell.length_a.free = True
    project._minimizer_max_iterations = 1
    project.fit()
    project.structures['pbso4'].cell.length_a.free = False
    with pytest.raises(ValueError, match='no free parameters'):
        project.fit()


def test_one_free_parameter_fits_the_intensities_too(tmp_path):
    project = _held('pd-neut-cwl_lbco-hrpt', tmp_path / 'project', 'le_bail')
    project.structures['lbco'].cell.length_a.free = True
    project.fit()
    assert list(project.experiments['hrpt'].extracted_intensities)


def test_an_independent_fit_needs_one_free_parameter_among_its_experiments(tmp_path):
    """The intensities of an experiment with nothing free are taken beside one that has some."""
    source = CLI / 'pd-neut-cwl_lbco-hrpt/project'
    target = tmp_path / 'project'
    shutil.copytree(source, target)
    for folder, name, twin in (('structures', 'lbco', 'second'), ('experiments', 'hrpt', 'again')):
        text = (source / folder / f'{name}.edi').read_text('utf-8')
        text = text.replace(f'data_{name}\n', f'data_{twin}\n', 1)
        text = text.replace('\nlbco 9', '\nsecond 9')
        (target / folder / f'{twin}.edi').write_text(text, 'utf-8')
    project = edi.Project.load(str(target))
    project.fitting_mode = 'independent'
    for structure in project.structures:
        structure.calc_method = 'le_bail'
    for parameter in project.free_parameters:
        parameter.free = False
    with pytest.raises(ValueError, match='no free parameters'):
        project.fit_independent()
    project.structures['lbco'].cell.length_a.free = True
    project.fit_independent()
    assert list(project.experiments['hrpt'].extracted_intensities)
    assert list(project.experiments['again'].extracted_intensities)


def test_the_command_line_refuses_it(tmp_path):
    _held('pd-neut-cwl_lbco-hrpt', tmp_path / 'project', 'le_bail').save()
    run = subprocess.run(
        [sys.executable, '-m', 'edi', 'fit', str(tmp_path / 'project'), '--dry'],
        capture_output=True,
        text=True,
        encoding='utf-8',
        check=False,
    )
    assert run.returncode != 0
    assert 'no free parameters' in run.stdout + run.stderr
