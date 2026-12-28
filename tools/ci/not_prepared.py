# SPDX-License-Identifier: BSD-3-Clause
"""Name the missing input in each test that needed it, after a step before the tests failed.

ci.yml puts the paths such a step should have made in EDI_NOT_PREPARED and starts the tests all the
same. A test whose failure names one of them says "not prepared", and a test that would skip for
want of one fails instead, so nothing is left out without a word.
"""

from __future__ import annotations

from collections.abc import Generator

import pytest


class NotPrepared:
    """Fail the tests that need one of the missing paths, and say so in the failure."""

    def __init__(self, missing: list[str]) -> None:
        self.missing = missing

    @pytest.hookimpl(wrapper=True)
    def pytest_runtest_makereport(
        self,
    ) -> Generator[None, pytest.TestReport, pytest.TestReport]:
        """Read the finished report before the recorder and the known reds do."""
        report = yield
        if not report.passed and not hasattr(report, 'wasxfail'):
            told = report.longrepr
            text = str(told[2] if isinstance(told, tuple) else told)
            shown = text.replace('\\', '/')
            if path := next((path for path in self.missing if path in shown), None):
                report.outcome = 'failed'
                report.longrepr = f'{text}\nnot prepared: the step that makes {path} failed'
        return report
