# SPDX-License-Identifier: BSD-3-Clause
"""Keep Python regression tests off the released example inputs."""

import os
import sys
from collections.abc import Iterator

import edi
import pytest

from tools.testing.project_fixtures import APP_DIR, CLI_DIR, ROOT

ROOTS = tuple(os.path.normcase(str(ROOT / path)) for path in (CLI_DIR, APP_DIR))
COPIES = {
    'shutil.copyfile',
    'shutil.copytree',
    'shutil.copystat',
    'shutil.copymode',
    'shutil.move',
}


class LiveExampleAccessError(RuntimeError):
    """An unmarked Python test attempted to use shipped examples."""


class ExampleGuard:
    """One audit policy for collection and execution within a pytest session."""

    def __init__(self) -> None:
        self.enabled = False
        self.item: pytest.Item | None = None
        self.allowed = False
        self.patch = pytest.MonkeyPatch()

    def audit(self, event: str, args: tuple) -> None:
        if not self.enabled or self.allowed:
            return
        if event in {'open', 'os.listdir', 'os.scandir', 'edi.tests.Project.load'}:
            paths = args[:1]
        elif event in COPIES:
            paths = args[:2]
        else:
            return
        for path in paths:
            if isinstance(path, int):
                continue
            name = '.' if path is None else os.fsdecode(path)
            # Keep the lexical path too, so a link inside the live tree cannot hide access.
            absolute = os.path.normcase(os.path.abspath(name))  # noqa: PTH100
            resolved = os.path.normcase(os.path.realpath(absolute))
            if any(
                candidate == root or candidate.startswith(root + os.sep)
                for candidate in (absolute, resolved)
                for root in ROOTS
            ):
                owner = self.item.nodeid if self.item is not None else 'test collection or setup'
                raise LiveExampleAccessError(
                    f'{owner}: live example {event} {absolute}; use the fixed input '
                    'or declare live_examples with a reason'
                )

    def pytest_sessionstart(self, session: pytest.Session) -> None:  # noqa: ARG002
        sys.addaudithook(self.audit)
        self.enabled = True
        load = edi.Project.load

        def audited_load(directory):
            # The native reader opens its files outside Python's open event.
            sys.audit('edi.tests.Project.load', directory)
            return load(directory)

        self.patch.setattr(edi.Project, 'load', staticmethod(audited_load))

    def pytest_sessionfinish(self, session: pytest.Session) -> None:  # noqa: ARG002
        self.enabled = False
        self.patch.undo()

    @pytest.hookimpl(wrapper=True, tryfirst=True)
    def pytest_runtest_protocol(self, item: pytest.Item, nextitem: pytest.Item | None) -> Iterator:  # noqa: ARG002
        self.item = item
        marker = item.get_closest_marker('live_examples')
        self.allowed = bool(
            marker
            and len(marker.args) == 1
            and isinstance(marker.args[0], str)
            and marker.args[0].strip()
        )
        try:
            return (yield)
        finally:
            self.item = None
            self.allowed = False


def pytest_configure(config: pytest.Config) -> None:
    config.addinivalue_line(
        'markers', 'live_examples(reason): this release check needs the live example files'
    )
    config.pluginmanager.register(ExampleGuard())
