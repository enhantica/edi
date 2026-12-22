# SPDX-License-Identifier: BSD-3-Clause
"""The fit sequence holds a non-positive-definite tensor and reports the moments modes set."""

from __future__ import annotations

import json
import shutil
from pathlib import Path

import edi
import pytest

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


def _reduced_chi_square(case: str, tmp_path: Path, held: set[str]) -> float:
    """A plain fit of the published model with `held` fixed at 0: the bound to reach."""
    (tmp_path / 'reduced').mkdir()
    project = edi.Project.load(str(_copy(case, tmp_path / 'reduced')))
    structure = project.structures['y2o3']
    for path in held:
        site, component = path.split('[', 1)[1].split('].')
        parameter = getattr(structure.atom_site_aniso[site], component)
        parameter.free = False
        parameter.value = 0.0
    fitted = project.analysis.fit()
    assert fitted.converged
    return fitted.reduced_chi_square


def test_a_tensor_that_is_not_positive_definite_is_held_and_retried(tmp_path):
    case = 'pd-neut-cwl_y2o3-spodi'
    expected = json.loads((EXAMPLES / case / 'expected.json').read_text(encoding='utf-8'))
    quantities = expected['quantities']
    report = edi.Project.load(str(_copy(case, tmp_path))).fit_sequence()

    assert report['status'] == 'completed'
    # The weak components are those a plain fit of the published model finds under two s.u.; they
    # are held at 0 and nothing else is.
    significance = _significance(case, tmp_path)
    assert len(significance) == 12
    weak = {path for path, ratio in significance.items() if ratio < 2}
    held = {row['path'] for row in report['held']}
    assert held == weak
    assert all(row['rule'] == 'undetermined' and row['value'] == 0 for row in report['held'])
    assert report['n_free'] == quantities['n_free']['value'] - len(held)
    # Every component is either fitted or held, so no site's tensor is lost on the way.
    fitted = {row['path'] for row in report['parameters']}
    assert set(significance) <= fitted | held
    # The model without the weak terms, fitted directly, is the bound: the sequence reaches it.
    reduced = _reduced_chi_square(case, tmp_path, held)
    assert report['reduced_chi_square'] <= reduced * (1 + 1e-4)
    adp = next(stage for stage in report['stages'] if stage['name'] == 'adp')
    assert adp['status'] == 'reduced'
    assert 'physical_check:adp_tensor:structure.atom_site_aniso[O1]' in adp['reason']
    assert 'structure.atom_site_aniso[O1].adp_11' in adp['retry_removed']
    coordinates = next(stage for stage in report['stages'] if stage['name'] == 'coordinates')
    # The coordinates' fit no longer determines a component the ADP stage kept, so it is held.
    assert coordinates['status'] == 'reduced'
    assert coordinates['retry_removed'] == ['structure.atom_site_aniso[Y2].adp_12']


def test_moments_set_by_the_magnetic_modes_are_reported(tmp_path):
    # The 2 K intake: the D20 points with the magnetic model described by modes, nothing freed. Its
    # last stage needs a little more than the standard 100 iterations.
    target = _copy('pd-neut-cwl_cosio-d20_2k', tmp_path)
    analysis = target / 'analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    assert text.count('_minimizer.type crysta\n') == 1
    raised = text.replace(
        '_minimizer.type crysta\n', '_minimizer.type crysta\n_minimizer.max_iterations 200\n'
    )
    analysis.write_text(raised, encoding='utf-8')
    project = edi.Project.load(str(target))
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

    assert report['status'] == 'completed'
    modes = [row for row in report['parameters'] if '.iso_magneticmode[' in row['path']]
    # The third mode is smaller than two standard uncertainties, so it is held at 0.
    assert len(modes) == 3
    third = [row for row in report['held'] if row['path'] == 'structure.iso_magneticmode[3].value']
    assert [(row['rule'], row['value']) for row in third] == [('undetermined', 0)]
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


# Free parameters no stage covers: a rule holds these, the closing stage frees the rest.
# The rules the sequence reports for the parameters it holds: a free occupancy or wavelength is
# fitted when the project anchors it, a parameter a physical check caught stays at its bound,
# and one smaller than two standard uncertainties (a weak background point) is held.
CLOSING_CASES = {
    'pd-neut-cwl_lmo-echidna': {},
    'pd-neut-cwl_lamn-3t2': {'undetermined': 1},
    'pd-neut-cwl_lab6-11b-echidna_tch-fcj': {'undetermined': 1},
    'pd-neut-tof_cecoal-polaris': {'physical_check:occupancy': 1, 'undetermined': 2},
    # Its asymmetry stage holds bank 2's rise as undetermined; the closing trial of that
    # term alone, after the plateau, frees and keeps it. Banks 3-5 have a negative base
    # rise, so their rise_alpha_1 from zero leaves no peak and the engine refuses it.
    'pd-neut-tof_ncaf-wish-5bank_start-5': {'undetermined': 2, 'engine_refusal': 3},
}


@pytest.mark.parametrize('case', sorted(CLOSING_CASES))
def test_every_free_parameter_is_fitted_or_held_by_a_rule(case, tmp_path):
    expected = json.loads((EXAMPLES / case / 'expected.json').read_text(encoding='utf-8'))
    reference = expected['quantities']['n_free']['value']
    project = edi.Project.load(str(_copy(case, tmp_path)))
    report = project.fit_sequence()

    assert report['status'] == 'completed'
    rules = {}
    for row in report['held']:
        rules[row['rule']] = rules.get(row['rule'], 0) + 1
    assert rules == CLOSING_CASES[case]
    assert report['n_free'] == reference - len(report['held'])
    one_fit = report['one_fit']
    if one_fit['status'] == 'accepted':
        assert report['weighted_sum_of_squares'] == one_fit['weighted_sum_of_squares']
    elif one_fit['reason'].startswith('check_failed:'):
        # A physical check outranks a lower objective: the parameter it names is the one held.
        assert one_fit['reason'].split(':', 2)[2] in {row['path'] for row in report['held']}
    elif one_fit['weighted_sum_of_squares'] is not None:
        assert report['weighted_sum_of_squares'] <= one_fit['weighted_sum_of_squares']
    closing = [stage for stage in report['stages'] if stage['name'] == 'closing']
    # A size or strain model closes after the rest, in a row of its own.
    assert len(closing) == (2 if case == 'pd-neut-cwl_lamn-3t2' else 1)
    assert report['stages'][-len(closing) :] == closing
    # A closing stage is reduced when a check held one of its parameters.
    for stage in closing:
        assert stage['status'] == ('reduced' if stage['retry_removed'] else 'accepted')
    held = {row['path'] for row in report['held']}
    assert all(set(stage['retry_removed']) <= held for stage in closing)
    assert 'Held by a rule' in report['table'] or not report['held']
    if case == 'pd-neut-cwl_lamn-3t2':
        # A strain coefficient is named by its basis label, as the fit's correlations name it.
        names = {row['name'] for row in report['parameters']}
        assert 'pattern.microstructure_strain_coefficient.LaMnO3.S040.value' in names


def test_a_tensor_held_in_its_stage_is_freed_again_at_the_end(tmp_path):
    # Auto fit on Y2O3, nothing selected: the ADP stage holds O1's tensor for its check, and the
    # reintroduction, without the optional widths, frees it again. The end is the published model
    # with its weak components held, fitted directly.
    case = 'pd-neut-cwl_y2o3-spodi'
    project = edi.Project.load(str(_copy(case, tmp_path)))
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence()

    assert report['status'] == 'completed'
    adp = next(stage for stage in report['stages'] if stage['name'] == 'adp')
    assert 'physical_check:adp_tensor:structure.atom_site_aniso[O1]' in adp['reason']
    reintroduction = report['terminal_trials'][0]
    assert reintroduction['name'] == 'reintroduction'
    assert reintroduction['status'] == 'accepted'
    assert 'structure.atom_site_aniso[O1].adp_11' in reintroduction['tried']
    assert not any('broad_lorentz' in path for path in reintroduction['tried'])
    # Each width is tried once more at the end. What the check names in that fit is held and the
    # width fitted again without it, before the trial is given up and the kept result stays.
    late = [row for row in report['terminal_trials'] if row['name'] == 'reintroduction'][1:]
    assert late and all(row['status'] == 'rejected' for row in late)
    assert any(len(row['reason'].split('; ')) > 1 for row in late)
    significance = _significance(case, tmp_path)
    weak = {path for path, ratio in significance.items() if ratio < 2}
    held = report['held']
    rules = {row['path']: row['rule'] for row in held if '.atom_site_aniso[' in row['path']}
    assert rules == dict.fromkeys(weak, 'undetermined')
    fitted = {row['path'] for row in report['parameters']}
    assert set(significance) <= fitted | set(rules)
    assert report['reduced_chi_square'] <= _reduced_chi_square(case, tmp_path, weak) * (1 + 1e-4)


def test_an_undetermined_tensor_diagonal_is_held_where_it_started(tmp_path):
    # Taurine starts from zero tensors. S1's adp_22 is below two standard uncertainties, so it goes
    # back to its start, never to a value of the fit that could not tell it, and adp_33 is kept.
    case = 'sc-neut-tof_taurine-senju'
    project = edi.Project.load(str(_copy(case, tmp_path)))
    report = project.fit_sequence()

    assert report['status'] == 'completed'
    held = {row['path']: row for row in report['held'] if '.atom_site_aniso[' in row['path']}
    assert held['structure.atom_site_aniso[S1].adp_22']['rule'] == 'undetermined'
    assert {row['value'] for row in held.values()} == {0}
    assert 'structure.atom_site_aniso[S1].adp_33' in {row['path'] for row in report['parameters']}
