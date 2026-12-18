# SPDX-License-Identifier: BSD-3-Clause
"""The fit sequence holds a non-positive-definite tensor and reports the moments modes set."""

from __future__ import annotations

import json
import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[1]
EXAMPLES = ROOT / 'docs/user/cli'


def _copy(case: str, tmp_path: Path) -> Path:
    target = tmp_path / case
    shutil.copytree(EXAMPLES / case / 'project', target)
    return target


def test_a_tensor_that_is_not_positive_definite_is_held_and_retried(tmp_path):
    case = 'pd-neut-cwl_y2o3-spodi'
    expected = json.loads((EXAMPLES / case / 'expected.json').read_text(encoding='utf-8'))
    quantities = expected['quantities']
    report = edi.Project.load(str(_copy(case, tmp_path))).fit_sequence()

    assert report['status'] == 'completed'
    assert report['n_free'] == quantities['n_free']['value']
    pin = quantities['reduced_chi_square']
    assert abs(report['reduced_chi_square'] - pin['value']) <= pin['tol_abs']
    adp = next(stage for stage in report['stages'] if stage['name'] == 'adp')
    assert adp['status'] == 'reduced'
    assert 'physical_check:adp_tensor:structure.atom_site_aniso[O1]' in adp['reason']
    assert 'structure.atom_site_aniso[O1].adp_11' in adp['retry_removed']
    coordinates = next(stage for stage in report['stages'] if stage['name'] == 'coordinates')
    assert coordinates['status'] == 'accepted'


def test_moments_set_by_the_magnetic_modes_are_reported(tmp_path):
    # The 2 K intake: the D20 points with the magnetic model described by modes, nothing freed.
    project = edi.Project.load(str(_copy('pd-neut-cwl_cosio-d20_2k', tmp_path)))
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
    assert len(modes) == 4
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
# fitted when the project anchors it, a parameter a physical check caught stays at its bound.
CLOSING_CASES = {
    'pd-neut-cwl_lmo-echidna': {},
    'pd-neut-cwl_lamn-3t2': {},
    'pd-neut-cwl_lab6-11b-echidna_tch-fcj': {},
    'pd-neut-tof_cecoal-polaris': {'physical_check:occupancy': 1},
    'pd-neut-tof_ncaf-wish-5bank_start-5': {},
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
    assert len(closing) == 1 and report['stages'][-1] is closing[0]
    # The closing stage is reduced when a physical check held one of its parameters.
    assert closing[0]['status'] == ('reduced' if report['held'] else 'accepted')
    assert 'Held by a rule' in report['table'] or not report['held']
    if case == 'pd-neut-cwl_lamn-3t2':
        # A strain coefficient is named by its basis label, as the fit's correlations name it.
        names = {row['name'] for row in report['parameters']}
        assert 'pattern.microstructure_strain_coefficient.LaMnO3.S040.value' in names


def test_a_reintroduced_tensor_that_fails_again_is_held_and_the_rest_fitted(tmp_path):
    # Auto fit on Y2O3, nothing selected: at the end O1's tensor fails again, Y1's passes.
    project = edi.Project.load(str(_copy('pd-neut-cwl_y2o3-spodi', tmp_path)))
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence()

    assert report['status'] == 'completed'
    reintroduction = report['terminal_trials'][0]
    assert reintroduction['name'] == 'reintroduction'
    assert reintroduction['status'] == 'accepted'
    assert any(
        path.startswith('structure.atom_site_aniso[O1].')
        for path in reintroduction['retry_removed']
    )
    y1 = [
        row
        for row in report['parameters']
        if row['path'].startswith('structure.atom_site_aniso[Y1].adp_')
    ]
    assert y1 and all(row['value'] != row['start'] for row in y1)
