# SPDX-License-Identifier: BSD-3-Clause
"""A single fit changes one experiment; the others keep their background and relations."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[1]
EXAMPLE = ROOT / 'docs/user/cli/pd-neut-xray-cwl_pbso4-d1a-lab/project'


@pytest.fixture
def project(tmp_path: Path) -> edi.Project:
    target = tmp_path / 'project'
    shutil.copytree(EXAMPLE, target)
    loaded = edi.Project.load(str(target))
    loaded.fitting_mode = 'single'
    for parameter in loaded.free_parameters:
        parameter.free = False
    first = next(iter(loaded.experiments))
    next(iter(first.linked_structures)).scale.free = True
    return loaded


def _rows(experiment) -> list[tuple[float, float]]:
    return [(point.position, point.intensity.value) for point in experiment.background]


@pytest.mark.parametrize('staged', [False, True])
def test_a_due_background_of_another_experiment_is_left_alone(project, staged):
    first, second = project.experiments
    for experiment in (first, second):
        experiment.background_estimate.mode = 'auto'
    before = _rows(first), _rows(second)
    if staged:
        assert project.fit_sequence()['scope'] == [first.name]
    else:
        project.fit()
    assert _rows(second) == before[1]
    if not staged:
        assert _rows(first) != before[0]


def _tie(project, names: dict[str, object], expression: str) -> None:
    for name, parameter in names.items():
        project.analysis.aliases.create(id=name, param=parameter)
    project.analysis.constraints.create(id='1', expression=expression)


@pytest.mark.parametrize('staged', [False, True])
def test_a_relation_of_another_experiment_alone_is_left_out(project, staged):
    first, second = project.experiments
    peak = second.peak_profile
    _tie(project, {'u': peak.mixing_eta_0, 'w': peak.mixing_eta_1}, 'u = w + 0.5')
    held = peak.mixing_eta_0.value, peak.mixing_eta_1.value
    if staged:
        report = project.fit_sequence()
        assert report['status'] == 'completed', report['reason']
        assert report['scope'] == [first.name]
    else:
        project.fit()
    assert (peak.mixing_eta_0.value, peak.mixing_eta_1.value) == held


def test_a_relation_tying_the_fitted_experiment_to_another_is_refused(project):
    first, second = project.experiments
    tied = {'a': first.peak_profile.mixing_eta_0, 'b': second.peak_profile.mixing_eta_0}
    _tie(project, tied, 'a = b')
    with pytest.raises(ValueError, match='ties parameters of experiments'):
        project.fit()
    report = project.fit_sequence()
    assert report['status'] == 'handed_back' or 'ties parameters' in str(report)
