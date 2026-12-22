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


def _report(
    *fits: tuple[str, list[str]], path: str = BACKGROUND, rule: str = 'undetermined'
) -> dict:
    stage = {'name': 'background', 'status': 'reduced', 'tried': [path], 'accepted': []}
    return {
        'held': [{'path': path, 'rule': rule, 'value': 0.871}],
        'parameters': [],
        'stages': [{'name': 'scale', 'status': 'skipped', 'tried': []}, stage],
        'fits': [
            {'stage': 'background', 'stage_index': 1, 'reason': reason, 'held': held}
            for reason, held in fits
        ],
    }


def _dispositions(report: dict, case: str = CASE) -> tuple[int, list[str], list[str]]:
    matrix = _matrix()
    expected = matrix.load(matrix.CASES / case / 'expected.json', {})
    failed, questions = [], []
    credited, _ = matrix.hold_dispositions(case, report, expected, failed, questions)
    return credited, failed, questions


def test_a_hold_without_proof_that_the_reference_refined_it_stays_open():
    credited, failed, questions = _dispositions(
        _report((f'check_failed:undetermined:{BACKGROUND}', []), ('', [BACKGROUND]))
    )
    assert (credited, failed) == (0, [])
    assert len(questions) == 1
    assert 'no FullProf archive shows that the reference refined it' in questions[0]


def test_a_hold_is_credited_when_the_archive_gives_its_value_a_deviation():
    case, path = (
        'pd-neut-tof_cecoal-polaris_chebyshev',
        'experiment.instrument_profile.broad_lorentz_gamma_1',
    )
    refused = _report(('objective_rose', []), path=path, rule='objective_rose')
    credited, failed, _ = _dispositions(refused, case)
    assert (credited, failed) == (1, [])


def test_another_attempts_reason_credits_nothing():
    other = 'experiment.background[4].coef'
    failure = [f'{BACKGROUND} held by undetermined, but no fit of the report records it']
    # The first fit failed for another term; this one went at the retry, for another rule.
    for fits in (
        [(f'check_failed:undetermined:{other}', []), ('objective_rose', [other])],
        [(f'check_failed:undetermined:{other}', [BACKGROUND]), ('', [BACKGROUND, other])],
        [('objective_rose', []), ('', [BACKGROUND])],
        [('', [])],
    ):
        credited, failed, _ = _dispositions(_report(*fits))
        assert (credited, failed) == (0, failure)


def test_two_holds_under_one_fullprof_code_are_one_direction():
    matrix = _matrix()
    ledger = {'credited': set(), 'owned': set(), 'failed': [], 'questions': [], 'codes': set()}
    ledger['archive'] = lambda *_: {'value': 1.0, 'name': 'shared', 'code': 7}
    report = _report(('not_lower', []), rule='not_lower')
    report['stages'][1]['tried'] = ['a', 'b']
    credited = [
        matrix.credit_stage_hold(
            CASE, report, {'path': path, 'rule': 'not_lower'}, None, path, ledger
        )
        for path in ('a', 'b')
    ]
    assert credited == [1, 0]
    assert ledger['failed'] == []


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
