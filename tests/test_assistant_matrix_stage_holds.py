# SPDX-License-Identifier: BSD-3-Clause
"""A staged fit's own holds are information in the matrix and change no verdict (ADR-0124)."""

from __future__ import annotations

import importlib.util
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
CASE = 'pd-neut-cwl_lamn-3t2'


def _matrix():
    spec = importlib.util.spec_from_file_location(
        'assistant_matrix', ROOT / 'tools/assistant_matrix.py'
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _held(path: str, value: float, rule: str = 'undetermined') -> dict:
    return {
        'held': [{'path': path, 'rule': rule, 'value': value}],
        'parameters': [],
        'stages': [],
        'fits': [],
    }


@pytest.mark.parametrize('rule', ['undetermined', 'not_lower', 'objective_rose', 'engine_refusal'])
def test_a_staged_fit_hold_is_information_and_credits_no_count(rule):
    matrix = _matrix()
    case, path = 'pd-neut-tof_ceo2-pearl_polynomial', 'experiment.instrument_profile.rise_alpha_1'
    expected = matrix.load(matrix.CASES / case / 'expected.json', {})
    failed, questions = [], []
    credited = matrix.hold_dispositions(case, _held(path, 0.0, rule), expected, failed, questions)
    assert credited == (0, set())
    assert failed == []
    assert len(questions) == 1
    assert questions[0].endswith('information only')


def test_a_count_difference_fails_once_and_a_held_value_is_still_compared():
    matrix = _matrix()
    case = 'pd-neut-tof_ceo2-pearl_polynomial'
    count = matrix.load(matrix.CASES / case / 'expected.json', {})['quantities']['n_free']['value']
    report = _held('experiment.instrument_profile.rise_alpha_1', 9.0)
    report |= {'n_free': int(count) - 1, 'n_points': 1, 'reduced_chi_square': 1.0, 'rwp': 0.1}
    failed = matrix.compare(case, report)['failed']
    assert [row for row in failed if row.startswith('n_free')] == [
        f'n_free {int(count) - 1} vs {count}'
    ]
    assert any(row.startswith('param.rise_alpha_1.value 9.0 vs') for row in failed)


def test_an_unfitted_beer_term_is_compared_whatever_rule_held_it():
    matrix = _matrix()
    oracles = matrix.reference_oracles()
    record = matrix.load(matrix.ROOT / 'tests/fixtures/cwl_family/beer-fullprof.json', {})
    name = 'expt_s2.background.1.intensity'
    fitted = [{'name': key} for key in oracles.current_beer_names(record['parameters'])]
    path = 'experiments[expt_s2].background[1].intensity'
    for rule in ('undetermined', 'any_other'):
        report = _held(path, 0.0167, rule)
        report['parameters'] = [row for row in fitted if row['name'] != name]
        assert matrix.beer_unfitted(oracles, report) == ([name], [])
        report['held'][0]['value'] = 0.5
        assert len(matrix.beer_unfitted(oracles, report)[1]) == 1
    report['held'] = []
    assert len(matrix.beer_unfitted(oracles, report)[1]) == 1


def test_a_held_path_maps_to_the_record_label():
    matrix = _matrix()
    labels = {
        'experiment.background[5].coef': 'background[4]',
        'experiments[a].background[1].intensity': 'a.background[0]',
        'structure.iso_magneticmode[3].value': 'iso_magneticmode.3.value',
        'experiment.microstructure_strain_coefficient[LaMnO3].S004': (
            'microstructure_strain_coefficient.S004'
        ),
        'experiment.instrument_profile.decay_beta_1': 'decay_beta_1',
        'structure.atom_site_aniso[S1].adp_22': 'S1.adp_22',
    }
    assert {path: matrix.held_label(path, 1, 2 if '[a]' in path else 1) for path in labels} == (
        labels
    )


def test_the_release_stage_without_a_tie_counts_as_nothing_to_fit():
    matrix = _matrix()
    assert 'no_tie' in matrix.skip_reasons({'name': 'asymmetry_release'})
    assert 'no_tie' not in matrix.skip_reasons({'name': 'asymmetry'})


def test_a_shared_copy_is_freed_again_with_the_parameter_it_shares():
    matrix = _matrix()
    shared = matrix.shared_names('sc-neut-tof_taurine-senju')
    assert 'extinction.coefficient_11' in shared
    first, copy = (f'experiments[senju_{n}].extinction.coefficient_11' for n in (1, 2))
    other = 'experiments[senju_2].extinction.coefficient_22'
    report = {
        'status': 'completed',
        'held': [],
        'stages': [{'name': 'extinction', 'retry_removed': [first, copy, other]}],
    }
    reintroduction = {'name': 'reintroduction', 'accepted': [first]}
    freed = matrix.final_dispositions(report, [reintroduction], lower=False, shared=shared)
    assert {first, copy} <= freed
    assert other not in freed
