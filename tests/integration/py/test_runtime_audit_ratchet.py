# SPDX-License-Identifier: BSD-3-Clause
"""The runtime audit's list of slow tests: a line stays while its test has no measured time.

The audit's rule is that an unmeasured test is neither slow nor fast. The bound of the integration
tier, 1 s, is the published one; the times here are chosen on either side of it.
"""

import importlib.util
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
SLOW = 'tests/integration/py/test_table.py::test_slow'
OTHER = 'tests/integration/py/test_table.py::test_other'


@pytest.fixture
def audit(monkeypatch):
    """Run the audit on given times, unmeasured tests and listed slow tests."""
    spec = importlib.util.spec_from_file_location(
        'runtime_audit', ROOT / 'tools/checks/per_pr_runtimes.py'
    )
    module = importlib.util.module_from_spec(spec)
    monkeypatch.setitem(sys.modules, 'runtime_audit', module)
    spec.loader.exec_module(module)

    def run(times: dict[str, float], unmeasured: set[str], listed: set[str]) -> int:
        monkeypatch.setattr(module, 'load_manifest', lambda: (30.0, times))
        monkeypatch.setattr(module, 'load_unmeasured', lambda: unmeasured)
        monkeypatch.setattr(module, 'parse_breach_baseline', lambda: listed)
        monkeypatch.setattr(module, 'load_module_costs', dict)
        monkeypatch.setattr(module, 'nightly_paths', set)
        monkeypatch.setattr(module, 'collect_nodeids', lambda _excluded: [*times, *unmeasured])
        return module.check()

    return run


def test_a_listed_test_without_a_time_keeps_its_line(audit):
    assert audit({OTHER: 0.2}, {SLOW}, {SLOW}) == 0, 'no time is no proof that a test is fast'


def test_a_listed_test_measured_as_fast_must_leave_the_list(audit, capsys):
    assert audit({OTHER: 0.2, SLOW: 0.9}, set(), {SLOW}) == 1, 'a line goes when its test is fast'
    assert SLOW in capsys.readouterr().err, 'the audit names the line that has to go'


def test_a_listed_test_that_no_longer_exists_must_leave_the_list(audit, capsys):
    assert audit({OTHER: 0.2}, set(), {SLOW}) == 1, 'a line goes with its test'
    assert SLOW in capsys.readouterr().err, 'the audit names the line that has to go'


def test_a_slow_test_outside_the_list_is_refused_beside_an_unmeasured_one(audit, capsys):
    assert audit({OTHER: 1.2}, {SLOW}, {SLOW}) == 1, 'a slow test needs a line'
    errors = capsys.readouterr().err
    assert OTHER in errors, 'the audit names the slow test without a line'
    assert SLOW not in errors, 'the listed test without a time is no error'
