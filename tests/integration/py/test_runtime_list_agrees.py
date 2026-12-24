# SPDX-License-Identifier: BSD-3-Clause
"""The committed runtime table and the list of slow tests agree, without building anything.

The full audit asks pytest for all tests and so runs only in the full CI. This half needs only the
committed files, and a pull request sees it.
"""

from __future__ import annotations

import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/checks'))
import per_pr_runtimes as audit  # noqa: E402

NODE = 'tests/system/py/test_small.py::test_slow'


def test_each_test_over_its_bound_is_listed_and_each_listed_test_is_over_it() -> None:
    bounds = {'unit': 0.1, 'integration': 1.0}
    listed = audit.parse_breach_baseline()
    times, holes = {}, set()
    with audit.MANIFEST.open(encoding='utf-8') as table:
        for line in table:
            if line.startswith(('0.0', '#', '\n')):  # below every bound, or not a row
                continue
            value, _, node = line.rstrip('\n').partition('\t')
            if value.startswith('UNMEASURED'):
                holes.add(node)
            else:
                times[node] = float(value)
    # A test outside the unit and integration folders has the system bound.
    over = {
        node
        for node, seconds in times.items()
        if seconds
        >= next((b for tier, b in bounds.items() if node.startswith(f'tests/{tier}/')), 5.0)
    }
    assert over - listed == set(), 'slow, but not in tests/threshold-breaches.md'
    assert listed - over - holes == set(), 'in tests/threshold-breaches.md, but no longer slow'


@pytest.mark.parametrize(
    ('seconds', 'code', 'said'),
    [
        (None, 0, 'OK'),  # not measured: nobody knows, so the entry stays
        (7.0, 0, 'OK'),
        (1.0, 1, 'no longer breach'),  # measured below 5 s: the entry goes
    ],
)
def test_a_listed_test_counts_as_repaired_only_when_it_was_timed(
    monkeypatch, capsys, seconds, code, said
) -> None:
    measured = {} if seconds is None else {NODE: seconds}
    monkeypatch.setattr(audit, 'load_manifest', lambda: (0.0, measured))
    monkeypatch.setattr(audit, 'load_unmeasured', lambda: {NODE} - set(measured))
    monkeypatch.setattr(audit, 'load_module_costs', dict)
    monkeypatch.setattr(audit, 'collect_nodeids', lambda _excluded: [NODE])
    # The header of the real table is not this test's subject (a check some branches add).
    monkeypatch.setattr(audit, '_check_fixed_header', lambda _path: None, raising=False)
    monkeypatch.setattr(audit, 'parse_breach_baseline', lambda: {NODE})
    assert audit.check() == code, 'only a timed test below its bound leaves the list'
    done = capsys.readouterr()
    assert said in done.out + done.err, 'the audit says what it decided'
