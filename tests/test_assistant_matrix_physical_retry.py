# SPDX-License-Identifier: BSD-3-Clause
"""The matrix notes what a physical check held where no reference judges it (ADR-0124)."""

from __future__ import annotations

import importlib.util
from pathlib import Path

from tools.testing.project_fixtures import FIXTURES

ROOT = Path(__file__).resolve().parents[1]
ADP = 'structure.atom_sites[Co1].adp_iso'
X = 'structure.atom_sites[Co1].fract_x'


def _matrix():
    spec = importlib.util.spec_from_file_location(
        'assistant_matrix', ROOT / 'tools/assistant_matrix.py'
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    module.CASES = ROOT / FIXTURES
    return module


def test_a_hold_in_a_case_without_an_independent_reference_is_noted_not_failed():
    # LiF's FullProf archive is a calculated profile that refined nothing: its catalogue has no
    # independent reference, so a hold has nothing to be compared with; a fitted hold still fails.
    matrix = _matrix()
    held = {'path': 'experiment.absorption.mu_r', 'rule': 'absorption:no_anchor', 'value': 0.7}
    report = {'parameters': [], 'held': [held]}
    pins = {'quantities': {'rwp': {'value': 0.1, 'kind': 'regression-pin', 'tol_abs': 0.01}}}
    for expected in ({'quantities': {}}, pins):
        failed, questions = [], []
        matrix.hold_dispositions('pd-xray-cwl_lif_single', report, expected, failed, questions)
        assert failed == []
        assert questions and 'no independent reference' in questions[0]
    fitted = {'parameters': [{'path': held['path'], 'value': 0.9}], 'held': [held]}
    failed, questions = [], []
    matrix.hold_dispositions(
        'pd-xray-cwl_lif_single', fitted, {'quantities': {}}, failed, questions
    )
    assert failed == [f'{held["path"]} held by absorption:no_anchor yet reported as fitted']


def test_a_hold_in_a_fitted_reference_case_without_a_count_needs_its_value():
    # Sucrose on 11-BM: FullProf fitted the reference, the catalogue records its values but no
    # count, so nothing judges a hold of a direction the catalogue does not record.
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
