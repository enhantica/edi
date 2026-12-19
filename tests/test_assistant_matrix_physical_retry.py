# SPDX-License-Identifier: BSD-3-Clause
"""The matrix checks a physical retry by the outcome the sequence adopted (ADR-0124)."""

from __future__ import annotations

import importlib.util
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ADP = 'structure.atom_sites[Co1].adp_iso'
X = 'structure.atom_sites[Co1].fract_x'


def _matrix():
    spec = importlib.util.spec_from_file_location(
        'assistant_matrix', ROOT / 'tools/assistant_matrix.py'
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _stage(**changes):
    # A coordinates stage fitted again with an earlier stage's ADP held.
    stage = {
        'name': 'coordinates',
        'status': 'reduced',
        'reason': f'physical_check:adp_iso:{ADP}',
        'tried': [X],
        'accepted': [X],
        'retry_removed': [ADP],
        'undone': True,
        'first_stopping_rule': 'converged',
        'chi_square_trial': 5.0,
        'stopping_rule': 'converged',
        'chi_square_after': 4.0,
    }
    stage.update(changes)
    return stage


def test_a_hand_back_after_a_physical_retry_lists_no_holds():
    matrix = _matrix()
    report = {'status': 'handed_back', 'held': []}
    held = matrix.final_dispositions(report, [], lower=False)
    assert held is None
    assert matrix.accepted_stage_problem(_stage(), {ADP}, held) is None


def test_an_adopted_one_fit_accounts_for_the_direction_it_frees_again():
    matrix = _matrix()
    report = {'status': 'completed', 'held': [], 'one_fit': {'accepted': [X, ADP]}}
    held = matrix.final_dispositions(report, [], lower=True)
    assert held == {X, ADP}
    assert matrix.accepted_stage_problem(_stage(), {ADP}, held) is None


def test_a_completed_sequence_lists_the_direction_as_held_or_freed_again():
    matrix = _matrix()
    held_rows = [{'path': ADP, 'rule': 'physical_check:adp_iso', 'value': 0.1}]
    reintroduced = [{'name': 'reintroduction', 'status': 'accepted', 'accepted': [ADP]}]
    listed = matrix.final_dispositions({'status': 'completed', 'held': held_rows}, [], lower=False)
    assert listed == {ADP}
    completed = {'status': 'completed', 'held': []}
    freed = matrix.final_dispositions(completed, reintroduced, lower=False)
    assert freed == {ADP}
    problem = matrix.accepted_stage_problem(_stage(), {ADP}, set())
    assert problem and 'neither as held nor as freed again' in problem


def test_the_retry_receipt_and_origin_are_checked_in_every_outcome():
    matrix = _matrix()
    for held in (None, {ADP}):
        no_retry = matrix.accepted_stage_problem(_stage(undone=False), {ADP}, held)
        assert 'without a retry' in no_retry
        assert 'no stage had freed' in matrix.accepted_stage_problem(_stage(), set(), held)
        assert 'its physical check held' in matrix.accepted_stage_problem(
            _stage(accepted=[X, ADP], tried=[X, ADP]), set(), held
        )


def test_a_hold_in_a_case_without_an_independent_reference_is_noted_not_failed():
    # LiF's FullProf archive is a calculated profile that refined nothing: its catalogue has no
    # independent reference, so a hold has nothing to reconcile against; a fitted hold still fails.
    matrix = _matrix()
    held = {'path': 'experiment.absorption.mu_r', 'rule': 'absorption:no_anchor', 'value': 0.7}
    report = {'parameters': [], 'held': [held]}
    pins = {'quantities': {'rwp': {'value': 0.1, 'kind': 'regression-pin', 'tol_abs': 0.01}}}
    for expected in ({'quantities': {}}, pins):
        failed, questions = [], []
        credited, owned = matrix.hold_dispositions(
            'pd-xray-cwl_lif_single', report, expected, failed, questions
        )
        assert (credited, owned, failed) == (0, set(), [])
        assert questions and 'no independent reference' in questions[0]
    fitted = {'parameters': [{'path': held['path'], 'value': 0.9}], 'held': [held]}
    failed, questions = [], []
    matrix.hold_dispositions(
        'pd-xray-cwl_lif_single', fitted, {'quantities': {}}, failed, questions
    )
    assert failed == [f'{held["path"]} held by absorption:no_anchor yet reported as fitted']


def test_a_hold_in_a_fitted_reference_case_without_a_count_needs_its_value():
    # Sucrose on 11-BM: FullProf fitted the reference, the catalogue records its values but no
    # count, so a hold of a direction the catalogue does not record cannot be credited.
    matrix = _matrix()
    held = {'path': 'experiment.absorption.mu_r', 'rule': 'absorption:no_anchor', 'value': 0.7}
    report = {'parameters': [], 'held': [held]}
    fitted_reference = {
        'quantities': {'rwp': {'value': 0.0508, 'kind': 'reference', 'tol_abs': 0.001}}
    }
    failed, questions = [], []
    matrix.hold_dispositions(
        'pd-xray-cwl_sucrose-11bm', report, fitted_reference, failed, questions
    )
    assert failed and 'no reference value' in failed[0]
    assert not questions
