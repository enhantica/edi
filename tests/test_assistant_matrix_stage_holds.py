# SPDX-License-Identifier: BSD-3-Clause
"""The matrix credits a staged fit's own holds when a stage records them (ADR-0124)."""

from __future__ import annotations

import importlib.util
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CASE = 'pd-neut-cwl_lamn-3t2'
BACKGROUND = 'experiment.background[5].coef'


def _matrix():
    spec = importlib.util.spec_from_file_location(
        'assistant_matrix', ROOT / 'tools/assistant_matrix.py'
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _report(reason: str) -> dict:
    stage = {'name': 'background', 'status': 'reduced', 'reason': reason, 'tried': [BACKGROUND]}
    return {
        'held': [{'path': BACKGROUND, 'rule': 'undetermined', 'value': 0.871}],
        'parameters': [],
        'stages': [stage],
    }


def _dispositions(report: dict) -> tuple[int, list[str], list[str]]:
    matrix = _matrix()
    expected = matrix.load(matrix.CASES / CASE / 'expected.json', {})
    failed, questions = [], []
    credited, _ = matrix.hold_dispositions(CASE, report, expected, failed, questions)
    return credited, failed, questions


def test_a_hold_a_stage_records_is_credited_without_a_reference_value():
    credited, failed, questions = _dispositions(_report(f'undetermined:{BACKGROUND}'))
    assert (credited, failed) == (1, [])
    assert questions == [
        f'{CASE} {BACKGROUND}: held by undetermined by the staged fit; no reference value'
    ]


def test_a_hold_no_stage_records_fails():
    credited, failed, _ = _dispositions(_report('objective_rose'))
    assert credited == 0
    assert failed == [f'{BACKGROUND} held by undetermined, but no stage of the report records it']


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
