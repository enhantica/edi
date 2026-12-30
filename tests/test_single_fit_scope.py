# SPDX-License-Identifier: BSD-3-Clause
"""A single fit changes one experiment; the others keep their background and relations."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[1]
EXAMPLE = ROOT / 'tests/fixtures/projects/pd-neut-xray-cwl_pbso4-d1a-lab/project'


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
    """The background as it is written: the points, or the polynomial terms."""
    points = [(point.position, point.intensity.value) for point in experiment.background]
    return points + [(term.order, term.coef.value) for term in experiment.background_terms]


def _background_basis(experiment):
    estimate = experiment.background_estimate
    return (
        experiment.background_type,
        experiment.background_origin,
        experiment.background_x_min,
        experiment.background_x_max,
        estimate.mode,
        estimate.method,
        estimate.n_points,
        estimate.max_terms,
        estimate.use_model,
    )


def _make_due(project) -> None:
    """Both automatic backgrounds were estimated, then a range left out makes both due again."""
    for experiment in project.experiments:
        experiment.background_estimate.mode = 'auto'
    project.calculate()
    for experiment in project.experiments:
        experiment.excluded_regions.create(id='due', start=60.0, end=80.0)


@pytest.mark.parametrize('staged', [False, True])
def test_a_due_background_of_another_experiment_is_left_alone(project, tmp_path, staged):
    chosen, other = project.experiments
    next(iter(project.structures)).cell.length_a.free = True  # both experiments' structure
    _make_due(project)
    before, held = _rows(chosen), _rows(other)
    held_basis = _background_basis(other)
    assert len(before) != len(held), (
        'The independent banks start with different background row layouts'
    )
    assert held_basis[2:4] == (15, 160), (
        'The excluded Chebyshev bank has the authored nontrivial domain'
    )
    if staged:
        report = project.fit_sequence()
        assert report['status'] == 'completed', report['reason']
        assert report['scope'] == [chosen.name]
    else:
        project.fit()
    assert _rows(chosen) != before, "Completing Single publishes the chosen experiment's due rows"
    assert _rows(other) == held, (
        'The excluded experiment keeps its exact background positions, orders and values'
    )
    assert _background_basis(other) == held_basis, (
        'The excluded experiment keeps its domain and estimate settings'
    )
    project.save_as(str(tmp_path / 'saved'))
    saved = edi.Project.load(str(tmp_path / 'saved'))
    reopened = list(saved.experiments)[1]
    written = _rows(reopened)
    assert _background_basis(reopened) == held_basis, (
        'Save and reopen retain the excluded domain and estimate settings'
    )
    assert [row[0] for row in written] == [row[0] for row in held], (
        'The reopened background retains every authored point position or polynomial order'
    )
    assert [row[1] for row in written] == pytest.approx([row[1] for row in held], rel=1e-5), (
        "The reopened background retains every coefficient within the file's decimal precision"
    )


def test_a_refused_or_cancelled_fit_keeps_the_background(project):
    _make_due(project)
    before = [_rows(experiment) for experiment in project.experiments]
    project.fit(should_cancel=lambda: True)
    assert [_rows(experiment) for experiment in project.experiments] == before
    for parameter in project.free_parameters:
        parameter.free = False
    with pytest.raises(ValueError, match='no free parameters'):
        project.fit()
    assert [_rows(experiment) for experiment in project.experiments] == before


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
    values = [parameter.value for parameter in project.parameters]
    report = project.fit_sequence()
    assert (report['status'], report['project_restored']) == ('refused', True)
    assert "constraint '1' (a = b) ties parameters of experiments" in report['reason']
    assert [parameter.value for parameter in project.parameters] == values


@pytest.mark.parametrize('staged', [False, True])
def test_a_structure_only_a_disabled_link_names_is_left_alone(project, staged):
    """As after a magnetic model took over: the parent structure stays, its link switched off."""
    cosio = ROOT / 'data/collection/structures/cosio-magnetic.cif'
    project.structures.add_from_cif_path(str(cosio))
    first = next(iter(project.experiments))
    first.linked_structures.create(structure_id='isodistort-output', scale=1.0)
    link = list(first.linked_structures)[-1]
    idle = project.structures['isodistort-output']
    idle.cell.length_a.free = True
    link.enabled = False
    before, free = idle.cell.length_a.value, idle.cell.length_a.free
    if staged:
        report = project.fit_sequence()
        assert report['status'] == 'completed', report['reason']
    else:
        result = project.fit()
        assert not any('isodistort-output' in path for path in result.values)
    assert idle.cell.length_a.value == before
    assert idle.cell.length_a.free == free
    assert not link.enabled


def test_an_experiment_with_no_enabled_link_is_refused_by_name(project):
    first = next(iter(project.experiments))
    for link in first.linked_structures:
        link.enabled = False
    values = [parameter.value for parameter in project.parameters]
    # The text is a pin of today's message.
    expected = f"edi fit: experiment '{first.name}' links no structure; link one before fitting"
    with pytest.raises(ValueError, match=expected):
        project.fit()
    assert [parameter.value for parameter in project.parameters] == values
