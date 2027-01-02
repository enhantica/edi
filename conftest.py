# SPDX-License-Identifier: BSD-3-Clause
"""Repo-root conftest.

Exists so the repository root is on `sys.path` for plugin resolution: the autoloaded runtime fit
policy lives at `tools/testing/fit_policy.py`, and a conftest under `tests/` puts only `tests/` on
the path. Registered here rather than imported so the entry-point wrappers are installed before
any test module binds a bare reference to one.
"""

from __future__ import annotations

from pathlib import Path

import pytest

from tools.testing.source_guard import new_source_files, source_files

# Invariant I20: actual-entry-point sentinels in BOTH repos; this is edi's half.
pytest_plugins = (
    'tools.testing.fit_policy',
    'tools.testing.live_example_guard',
    'tools.testing.second_names',
)


_checkout = Path(__file__).resolve().parent
_source_inventory = pytest.StashKey[set[bytes]]()


def pytest_sessionstart(session: pytest.Session) -> None:
    if (_checkout / '.git').exists() and not session.config.option.collectonly:
        session.config.stash[_source_inventory] = source_files(_checkout)


def pytest_sessionfinish(session: pytest.Session) -> None:
    if _source_inventory not in session.config.stash:
        return
    message = new_source_files(_checkout, session.config.stash[_source_inventory])
    if not message:
        return
    session.exitstatus = pytest.ExitCode.TESTS_FAILED
    reporter = session.config.pluginmanager.get_plugin('terminalreporter')
    if reporter is None:
        print(message)
    else:
        reporter.write_line(message, red=True, bold=True)
