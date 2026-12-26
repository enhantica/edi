# SPDX-License-Identifier: BSD-3-Clause
"""The fit sequence holds a non-positive-definite tensor and reports the moments modes set."""

from __future__ import annotations

import json
import shutil
from pathlib import Path

import edi
import pytest

from tests.fixtures.assistant_sequence.after_first_fit import check_what_follows

ROOT = Path(__file__).resolve().parents[3]
EXAMPLES = ROOT / 'docs/user/cli'


def _copy(case: str, tmp_path: Path) -> Path:
    target = tmp_path / case
    shutil.copytree(EXAMPLES / case / 'project', target)
    return target


def _significance(case: str, tmp_path: Path) -> dict[str, float]:
    """|value| / s.u. of each tensor component in a plain fit of the published model."""
    (tmp_path / 'plain').mkdir()
    project = edi.Project.load(str(_copy(case, tmp_path / 'plain')))
    fitted = project.analysis.fit()
    assert fitted.converged
    return {
        path: abs(value) / fitted.uncertainty[path]
        for path, value in fitted.values.items()
        if '.atom_site_aniso[' in path and fitted.uncertainty.get(path)
    }


def _check_every_component_is_fitted(report: dict, tmp_path: Path) -> None:
    """A displacement is never held for being small. The end is as good as the published model."""
    case = 'pd-neut-cwl_y2o3-spodi'
    significance = _significance(case, tmp_path)
    assert len(significance) == 12
    assert any(ratio < 2 for ratio in significance.values()), 'Some components are small'
    fitted = {row['path'] for row in report['parameters']}
    assert set(significance) <= fitted, 'Every component of the tensors is fitted'
    (tmp_path / 'published').mkdir()
    published = edi.Project.load(str(_copy(case, tmp_path / 'published'))).analysis.fit()
    points = report['degrees_of_freedom'] + report['n_free']
    total = published.reduced_chi_square * (points - len(published.values))
    held = [row for row in report['held'] if row['rule'] == 'undetermined']
    # A width held as undetermined may cost four times the reduced chi-square.
    allowed = 4 * len(held) * published.reduced_chi_square
    assert report['weighted_sum_of_squares'] <= total * (1 + 1e-4) + allowed, (
        'The end is as good as one fit of the published model'
    )


def test_small_tensor_components_stay_fitted(tmp_path):
    case = 'pd-neut-cwl_y2o3-spodi'
    report = edi.Project.load(str(_copy(case, tmp_path))).fit_sequence()
    assert report['status'] == 'completed'
    _check_every_component_is_fitted(report, tmp_path)


def test_moments_set_by_the_magnetic_modes_are_reported(tmp_path):
    # The 2 K intake: the D20 points with the magnetic model described by modes, nothing freed. Its
    # last stage needs a little more than the standard 100 iterations.
    project = edi.Project.load(str(_copy('pd-neut-cwl_cosio-d20_2k', tmp_path)))
    project._minimizer_max_iterations = 200
    # The published model's relations name its own sites; the intake model has none of them.
    project.analysis.constraints.remove('biso_Co2')
    for alias in ('biso_Co1', 'biso_Co2'):
        project.analysis.aliases.remove(alias)
    del project.structures['cosio']
    project.structures.add_from_cif_path(
        str(ROOT / 'data/collection/structures/cosio-magnetic.cif')
    )
    experiment = project.experiments['d20']
    experiment.linked_structures.remove('cosio')
    experiment.linked_structures.create(structure_id='isodistort-output', scale=1.8)
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence()

    # Each site has its own displacement. One that ends below zero is held at zero where that costs
    # no more than F = 4. Otherwise it stays as it is, and the run says that it is not physical.
    fitted = [row for row in report['parameters'] if row['path'].endswith('.adp_iso')]
    zero = [row for row in report['held'] if row['path'].endswith('.adp_iso')]
    assert len(fitted) + len(zero) == 6, 'Every site has its displacement fitted or held'
    assert all(row['value'] == 0 for row in zero), 'What is held is held at zero'
    below = {row['path'] for row in fitted if row['value'] < 0}
    assert {row['path'] for row in report['warnings']} == below, 'Each one below zero is named'
    assert report['status'] == ('not_physical' if below else 'completed'), (
        'The status follows the displacements'
    )
    freedom = report['n_points'] - report['n_free']
    end = report['reduced_chi_square'] * freedom
    for path in below:
        costs = [
            (fit['chi_square'] * (freedom + 1) - end) / report['reduced_chi_square']
            for fit in report['fits']
            if fit['held'] == [path] and fit['chi_square'] is not None
        ]
        assert costs and min(costs) > 4, 'Zero was tried for it, and the fit is clearly worse'
    modes = [row for row in report['parameters'] if '.iso_magneticmode[' in row['path']]
    # The third mode is smaller than two standard uncertainties. It stays fitted and is named.
    assert len(modes) == 4
    third = 'structure.iso_magneticmode[3].value'
    assert report['undetermined'] == [third]
    assert not [row for row in report['held'] if '.iso_magneticmode[' in row['path']]
    moments = {row['label']: row['value'] for row in report['moments']}
    assert set(moments) == {
        'Co1_1.crystalaxis_x',
        'Co1_1.crystalaxis_y',
        'Co1_1.crystalaxis_z',
        'Co2_1.crystalaxis_y',
    }
    assert all(row['set_by'] == 'magnetic_modes' for row in report['moments'])
    # Each mode's norm times its cell length is 0.5 (the CIF), so a moment is half its amplitude.
    amplitude = {row['path'].split('[')[1].split(']')[0]: row['value'] for row in modes}
    assert abs(moments['Co2_1.crystalaxis_y'] - 0.5 * amplitude['4']) < 1e-3
    assert abs(moments['Co1_1.crystalaxis_y'] - 0.5 * amplitude['2']) < 1e-3
    assert 'Moment set by the magnetic modes' in report['table']


# What the one fit of all marked parameters holds, by rule. A free occupancy or wavelength is
# fitted when the project anchors it, and a parameter a physical check caught stays at its bound.
# No background point is held for being small.
MARKED_CASES = {
    'pd-neut-cwl_lmo-echidna': {},
    'pd-neut-cwl_lamn-3t2': {},
    'pd-neut-cwl_lab6-11b-echidna_tch-fcj': {},
    'pd-neut-tof_cecoal-polaris': {'physical_check:occupancy': 1},
    # An absorption term. Every rise is fitted from the project's value.
    'pd-neut-tof_ncaf-wish-5bank_start-5': {'undetermined': 1},
}


@pytest.mark.parametrize('case', sorted(MARKED_CASES))
def test_every_free_parameter_is_fitted_or_held_by_a_rule(case, tmp_path):
    expected = json.loads((EXAMPLES / case / 'expected.json').read_text(encoding='utf-8'))
    reference = expected['quantities']['n_free']['value']
    project = edi.Project.load(str(_copy(case, tmp_path)))
    report = project.fit_sequence()

    assert report['status'] == 'completed', 'The run ends with a result'
    check_what_follows(report)
    rules = {}
    for row in report['held']:
        rules[row['rule']] = rules.get(row['rule'], 0) + 1
    assert rules == MARKED_CASES[case]
    assert report['n_free'] == reference - len(report['held'])
    first = report['stages'][0]
    assert (first['name'], first['status']) == ('first_fit', 'accepted'), 'It is kept'
    held = {row['path'] for row in report['held']}
    fitted = {row['path'] for row in report['parameters']}
    assert set(first['tried']) == held | fitted, 'Every marked parameter is fitted or held'
    assert set(first['retry_removed']) == held, 'Its row names those it held'
    assert 'Held by a rule' in report['table'] or not report['held']
    if case == 'pd-neut-tof_ncaf-wish-5bank_start-5':
        assert {
            f'experiments[{bank}].instrument_profile.rise_alpha_1'
            for bank in ('wish_3_8', 'wish_4_7', 'wish_5_6')
        } <= fitted, 'The rise of the three banks with a negative base is fitted'
    if case == 'pd-neut-cwl_lamn-3t2':
        # A strain coefficient is named by its basis label, as the fit's correlations name it.
        names = {row['name'] for row in report['parameters']}
        assert 'pattern.microstructure_strain_coefficient.LaMnO3.S040.value' in names


def test_auto_fit_reaches_the_published_tensors(tmp_path):
    # Nothing is selected, so the groups find what to fit.
    project = edi.Project.load(str(_copy('pd-neut-cwl_y2o3-spodi', tmp_path)))
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence()
    assert report['status'] == 'completed'
    _check_every_component_is_fitted(report, tmp_path)


def test_a_small_tensor_component_that_starts_at_zero_is_fitted(tmp_path):
    # Taurine starts from zero tensors. S1's adp_22 ends below two standard uncertainties. It stays
    # fitted all the same, for a model with a tensor needs each of its components.
    project = edi.Project.load(str(_copy('sc-neut-tof_taurine-senju', tmp_path)))
    report = project.fit_sequence()

    assert report['status'] == 'completed'
    assert not [row for row in report['held'] if '.atom_site_aniso[' in row['path']]
    fitted = {row['path']: row for row in report['parameters']}
    small = fitted['structure.atom_site_aniso[S1].adp_22']
    assert small['su'] and abs(small['value']) < 2 * small['su']
    assert 'structure.atom_site_aniso[S1].adp_33' in fitted
