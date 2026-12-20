# SPDX-License-Identifier: BSD-3-Clause
"""A staged fit of independent powders starts from all of them, also after a one-bank cell fit."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[1]
EXAMPLE = ROOT / 'docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project'


@pytest.fixture
def project(tmp_path: Path) -> edi.Project:
    """The PbSO4 example, the laboratory pattern with a structure of its own: each fits alone."""
    target = tmp_path / 'project'
    shutil.copytree(EXAMPLE, target)
    structure = (target / 'structures/pbso4.edi').read_text(encoding='utf-8')
    (target / 'structures/pbso4_lab.edi').write_text(
        structure.replace('data_pbso4', 'data_pbso4_lab'), encoding='utf-8'
    )
    lab = target / 'experiments/lab.edi'
    lab.write_text(
        lab.read_text(encoding='utf-8').replace('\npbso4 ', '\npbso4_lab '), encoding='utf-8'
    )
    analysis = target / 'analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8').replace(
        '_fitting_mode.type joint', '_fitting_mode.type independent'
    )
    analysis.write_text(text[: text.index('loop_\n_joint_fit')], encoding='utf-8')
    loaded = edi.Project.load(str(target))
    for parameter in loaded.free_parameters:
        parameter.free = False
    return loaded


def _misfit(experiment) -> tuple[float, int]:
    """The weighted sum of squares of measured less calculated, over the points the fit uses."""
    data = experiment.data
    rows = [
        ((measured - calculated) / su) ** 2
        for measured, su, calculated, status in zip(
            data.intensity_meas,
            data.intensity_meas_su,
            data.intensity_calc,
            data.calc_status,
            strict=True,
        )
        if status == 'incl'
    ]
    return sum(rows), len(rows)


def test_the_start_is_pooled_over_every_experiment(project):
    project.calculate()
    misfits = [_misfit(experiment) for experiment in project.experiments]
    assert all(points for _, points in misfits)
    report = project.fit_sequence()
    first = next(stage for stage in report['stages'] if stage['status'] != 'skipped')
    assert first['cell_anchors'], 'A cell is fitted on one pattern before the stage'
    free = len(first['accepted'])  # a refit without a correlated parameter starts with one fewer
    points = sum(count for _, count in misfits)
    pooled = sum(chi_square for chi_square, _ in misfits) / (points - free)
    alone = [chi_square / (count - free) for chi_square, count in misfits]
    assert all(abs(one - pooled) > 0.01 * pooled for one in alone), 'The starts are told apart'
    assert first['chi_square_before'] == pytest.approx(pooled, rel=1e-6)
    assert report['status'] == 'completed', report['reason']
