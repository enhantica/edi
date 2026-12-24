# SPDX-License-Identifier: BSD-3-Clause
"""The matrix expects a release stage only where an FCJ tie was accepted (ADR-0124)."""

from __future__ import annotations

import copy
import importlib.util
import json
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
SINGLE = 'pd-xray-cwl_pbso4-lab'
JOINT = 'pd-neut-xray-cwl_pbso4-d1a-lab'


def _matrix():
    spec = importlib.util.spec_from_file_location(
        'assistant_matrix', ROOT / 'tools/assistant_matrix.py'
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _report(case):
    """A recorded report without release rows or relations."""
    path = ROOT / 'tests/fixtures/assistant_sequence' / case / 'chatgpt.json'
    report = copy.deepcopy(json.loads(path.read_text(encoding='utf-8'))['report'])
    report['stages'] = [row for row in report['stages'] if row['name'] != 'asymmetry_release']
    report['relations'] = []
    return report


def _add_release(report, status):
    """One release row per asymmetry row, after the last of them, as the sequence lists them."""
    rows = [row for row in report['stages'] if row['name'] == 'asymmetry']
    end = report['stages'].index(rows[-1]) + 1
    report['stages'][end:end] = [
        {'name': 'asymmetry_release', 'scope': row['scope'], 'tried': [], 'status': status}
        for row in rows
    ]


def _matches(case, report, *, completed=True):
    return _matrix().stage_schedule_matches(case, report, report['stages'], completed=completed)


@pytest.mark.parametrize('case', [SINGLE, JOINT])
@pytest.mark.parametrize('status', [None, 'skipped', 'rejected', 'accepted'])
def test_a_release_row_is_optional_and_follows_each_dataset(case, status):
    report = _report(case)
    if status:
        _add_release(report, status)
    assert _matches(case, report)


@pytest.mark.parametrize(('case', 'experiment'), [(SINGLE, 'lab'), (JOINT, 'd1a')])
def test_an_accepted_tie_needs_its_release(case, experiment):
    report = _report(case)
    report['relations'] = [{'id': f'fcj_dl_{experiment}', 'expression': '', 'enabled': True}]
    assert not _matches(case, report)
    _add_release(report, 'rejected')
    assert _matches(case, report)


def test_a_release_without_an_accepted_asymmetry_stage_is_refused():
    report = _report(SINGLE)
    _add_release(report, 'accepted')
    for row in report['stages']:
        if row['name'] == 'asymmetry':
            row['status'] = 'undone'
    assert not _matches(SINGLE, report)


def test_a_release_out_of_order_is_refused():
    report = _report(SINGLE)
    _add_release(report, 'skipped')
    rows = report['stages']
    at = next(i for i, row in enumerate(rows) if row['name'] == 'asymmetry')
    rows[at], rows[at + 1] = rows[at + 1], rows[at]
    assert not _matches(SINGLE, report)
