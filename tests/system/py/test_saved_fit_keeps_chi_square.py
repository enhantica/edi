"""A saved project describes its pattern as well as the fit did.

A saved value ends at the second digit of its uncertainty. That loses nothing while the pattern
determines every free parameter, so an example must not free two that it cannot tell apart.
"""

from __future__ import annotations

import re
import shutil
import subprocess
import sys
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]


@pytest.mark.parametrize('name', ['lbco-hrpt_start-2', 'lbco-hrpt_start-4', 'nio-d20_synthetic'])
def test_a_reopened_fit_keeps_its_reduced_chi_square(name: str, tmp_path: Path) -> None:
    project = tmp_path / 'project'
    shutil.copytree(ROOT / f'tests/fixtures/projects/pd-neut-cwl_{name}/project', project)
    run = subprocess.run(
        [sys.executable, '-m', 'edi', 'fit', str(project), '--report', 'machine'],
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )
    assert run.returncode == 0, 'the example fits and saves: ' + run.stdout + run.stderr
    fitted, free = (
        float(re.findall(rf'^{key}=(\S+)$', run.stdout, re.MULTILINE)[-1])
        for key in ('reduced_chi_square', 'n_free')
    )
    opened = edi.Project.load(project)
    opened.calculate()
    (experiment,) = opened.experiments
    data = experiment.data
    residuals = [
        (measured - calculated) / uncertainty
        for measured, calculated, uncertainty in zip(
            data.intensity_meas, data.intensity_calc, data.intensity_meas_su, strict=True
        )
    ]
    reopened = sum(residual**2 for residual in residuals) / (len(residuals) - free)
    # Rounding moves a value by at most 0.05 of its uncertainty, and chi-square by far less than 1.
    assert reopened == pytest.approx(fitted, rel=2e-4), (
        'the saved values describe the pattern as well as the fitted ones'
    )
