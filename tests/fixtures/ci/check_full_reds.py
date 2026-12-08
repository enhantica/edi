# SPDX-License-Identifier: BSD-3-Clause
"""Prove the full-dev baseline cannot turn an unlisted failure green."""

import sys

import pytest

from tools.ci import full_reds
from tools.ci.known_reds import Reporter

DECISION = 'a' * 40
NODE = 'tests/test_example.py::test_case'
DIAGNOSTIC = 'core/example.cpp:10 error [performance-move] unnecessary move'


def row(node=NODE, *, job='test-linux', kind='pytest', phase=None, decision=DECISION):
    return (
        '[[test]]\n'
        f'job = "{job}"\nkind = "{kind}"\nnodeid = "{node}"\n'
        'owner = "CI maintainers"\nreason = "Earlier failure"\n'
        'expires = 2099-01-08\nplatforms = ["Linux"]\n'
        + (f'setup_error = "{phase}"\n' if phase else '')
        + (f'owner_decision = "{decision}"\n' if decision else '')
    )


def test_shrink_only_and_phase_change():
    previous = full_reds.read(row())
    full_reds.ratchet({}, previous)
    full_reds.ratchet(previous, previous)
    for proposal in (row(phase='AssertionError'), row(job='test-windows')):
        with pytest.raises(ValueError, match='new owner decision'):
            full_reds.ratchet(full_reds.read(proposal), previous)
    with pytest.raises(ValueError, match='new owner decision'):
        full_reds.ratchet(full_reds.read(row(NODE + '2', decision=None)), previous)
    full_reds.ratchet(full_reds.read(row(NODE + '2', decision='b' * 40)), previous)


def test_job_and_platform_are_exact(tmp_path, monkeypatch):
    registry = tmp_path / 'registry.toml'
    job = 'crysta / python full · Linux · nightly 3/24'
    registry.write_text(row(job=job), encoding='utf-8')
    monkeypatch.setattr(full_reds, 'LIST', registry)
    monkeypatch.setenv('EDI_FULL_REDS', 'true')
    monkeypatch.setenv('EDI_FULL_REDS_JOB', job)
    monkeypatch.setenv('RUNNER_OS', 'Linux')
    assert set(full_reds.selected('pytest')) == {NODE}
    monkeypatch.setenv('EDI_FULL_REDS_JOB', job.replace('3/24', '4/24'))
    assert full_reds.selected('pytest') == {}
    monkeypatch.setenv('EDI_FULL_REDS_JOB', job)
    monkeypatch.setenv('RUNNER_OS', 'macOS')
    assert full_reds.selected('pytest') == {}
    monkeypatch.setenv('EDI_FULL_REDS', 'false')
    assert full_reds.selected('pytest') == {}


def test_analyzer_distinguishes_new_occurrences(tmp_path, monkeypatch):
    registry = tmp_path / 'registry.toml'
    registry.write_text(row(DIAGNOSTIC, job='static-linux', kind='clang-tidy'), encoding='utf-8')
    monkeypatch.setattr(full_reds, 'LIST', registry)
    monkeypatch.setenv('EDI_FULL_REDS', 'true')
    monkeypatch.setenv('GITHUB_JOB', 'static-linux')
    monkeypatch.setenv('RUNNER_OS', 'Linux')
    monkeypatch.setenv('GITHUB_WORKSPACE', '/checkout')
    monkeypatch.delenv('EDI_FULL_REDS_JOB', raising=False)
    log = tmp_path / 'tidy.log'
    known = '/checkout/core/example.cpp:10:2: error: unnecessary move [performance-move]'
    log.write_text(f'{known}\n', encoding='utf-8')
    args = ['full_reds', 'analyzer', 'clang-tidy', str(log)]
    monkeypatch.setattr(sys, 'argv', [*args, '1'])
    assert full_reds.main() == 0
    monkeypatch.setattr(sys, 'argv', [*args, '137'])
    assert full_reds.main() == 137
    monkeypatch.setattr(sys, 'argv', [*args, '1'])
    for extra in (known.replace(':10:', ':11:'), 'cc: error: an input file could not be opened'):
        log.write_text(f'{known}\n{extra}\n', encoding='utf-8')
        assert full_reds.main() == 1


def test_setup_identity_requires_the_recorded_exception():
    [(entry, _)] = full_reds.read(row(phase='AssertionError')).values()
    reporter = Reporter({NODE: entry})
    report = pytest.TestReport(
        NODE, ('tests/test_example.py', 6, 'test_case'), {}, 'failed', 'traceback', 'setup', []
    )
    report.crysta_error = 'TimeoutExpired'
    assert not reporter.matches(report)
    report.crysta_error = 'AssertionError'
    assert reporter.matches(report)
    report.when = 'call'
    assert not reporter.matches(report)


def test_coverage_requires_a_complete_failure_summary():
    summary = [f'FAILED {NODE} - AssertionError', '1 failed, 617 passed in 6.43s']
    assert full_reds.coverage_nodes(summary) == {NODE}
    assert full_reds.coverage_nodes(summary[:1]) == set()
    assert full_reds.coverage_nodes([*summary, 'ERROR collecting tests/test_bad.py']) == set()


def test_notebook_requires_a_matching_terminal_failure():
    lines = [
        'FAILED lesson-5.6: An error occurred while executing the following cell:',
        'RuntimeError: FitStatus.NO_STEP',
        '1 notebook(s) failed: lesson-5.6',
    ]
    assert full_reds.task_nodes('notebook', lines) == {'lesson-5.6 FitStatus.NO_STEP'}
    assert full_reds.task_nodes('notebook', lines[:2]) == set()
    assert full_reds.task_nodes('notebook', [*lines, 'FAILED lesson-5.7: RuntimeError']) == set()
