# SPDX-License-Identifier: BSD-3-Clause
"""Qualify the reviewed Linux App cases against the restored App and SDK."""

from __future__ import annotations

import tomllib
from pathlib import Path

import pytest

REGISTRY = Path(__file__).with_name('known-reds.toml')
CASES = (
    'test_real_single_crystal_report_chart_html_and_pdf[dark]',
    'test_real_single_crystal_report_chart_html_and_pdf[light]',
    'test_tooltip_uses_share_one_level_decision',
)
PHASES = ('setup', 'call', 'teardown')


def select(registry: Path) -> dict[str, str]:
    """Resolve each reviewed case to one exact Linux entry."""
    entries = tomllib.loads(registry.read_text(encoding='utf-8')).get('test', [])
    selected = {}
    for case in CASES:
        matches = [
            entry['nodeid']
            for entry in entries
            if entry['nodeid'].rsplit('::', 1)[-1] == case and 'Linux' in entry['platforms']
        ]
        if len(matches) != 1:
            raise ValueError(f'expected one Linux entry for {case}, found {len(matches)}')
        selected[case] = matches[0]
    return selected


class Verdicts:
    """Require an ordinary pass at every phase of every selected case."""

    def __init__(self) -> None:
        self.passed: set[tuple[str, str]] = set()
        self.nonpass = False

    def pytest_runtest_logreport(self, report: pytest.TestReport) -> None:
        if report.passed and not hasattr(report, 'wasxfail'):
            self.passed.add((report.nodeid, report.when))
        else:
            self.nonpass = True


def main() -> int:
    """Run the exact nodes and print their successful ordinary verdicts."""
    try:
        cases = select(REGISTRY)
    except ValueError as error:
        raise SystemExit(f'App case qualification: {error}') from error
    verdicts = Verdicts()
    status = pytest.main(
        ['-p', 'no:tools.ci.known_reds', '-q', *cases.values()], plugins=[verdicts]
    )
    if status != pytest.ExitCode.OK:
        return int(status)
    expected = {(node, phase) for node in cases.values() for phase in PHASES}
    if verdicts.nonpass or verdicts.passed != expected:
        raise SystemExit('App case qualification: expected all selected cases to pass ordinarily')
    for case in cases:
        print(f'Linux ordinary pass: {case}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
