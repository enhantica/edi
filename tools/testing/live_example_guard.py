# SPDX-License-Identifier: BSD-3-Clause
"""Keep Python regression tests off the released example inputs."""

import os
import sys
from collections.abc import Iterator
from types import FrameType

import edi
import pytest

from tests.fixtures.scan_app.build_probe import fingerprint
from tests.fixtures.scan_timing.contract import source_hashes
from tools.testing.project_fixtures import APP_DIR, CLI_DIR, ROOT, published_example_ids

ROOTS = tuple(os.path.normcase(str(ROOT / path)) for path in (CLI_DIR, APP_DIR))
# `report` lets each refused read through and lists them all in one failure at the session's end.
REPORT = os.environ.get('EDI_LIVE_EXAMPLE_READS') == 'report'
# Read here, before tools/ci/outcomes.py takes it out of the environment.
PART = os.environ.get('EDI_OUTCOME_PART', 'tests')
PUBLISHED_IDS_READER = published_example_ids.__code__
PUBLISHED_IDS_CALLERS = {
    str(ROOT / 'tests/integration/py/test_example_catalogue.py'),
    str(ROOT / 'tests/system/slow/test_live_example_quality.py'),
}
# A receipt binds a program to every source file it was built from, examples included. These two
# hash the whole tree and return only names and digests, so no test takes its input from them.
SOURCE_FINGERPRINTS = {fingerprint.__code__, source_hashes.__code__}
COPIES = {
    'shutil.copyfile',
    'shutil.copytree',
    'shutil.copystat',
    'shutil.copymode',
    'shutil.move',
}


class LiveExampleAccessError(RuntimeError):
    """An unmarked Python test attempted to use shipped examples."""


def fingerprints_sources(frame: FrameType | None) -> bool:
    """Whether the access comes from a source fingerprint, below the library's own frames."""
    while frame is not None:
        if frame.f_code in SOURCE_FINGERPRINTS:
            return True
        frame = frame.f_back
    return False


class ExampleGuard:
    """One audit policy for collection and execution within a pytest session."""

    def __init__(self) -> None:
        self.enabled = False
        self.item: pytest.Item | None = None
        self.allowed = False
        self.patch = pytest.MonkeyPatch()
        self.reads: dict[tuple[str, str], str] = {}  # the test and the path -> the event

    def audit(self, event: str, args: tuple) -> None:
        if not self.enabled:
            return
        if event == 'open':
            reader = sys._getframe(1)
            if reader.f_code is PUBLISHED_IDS_READER:
                caller = reader.f_back
                if caller is None or caller.f_code.co_filename not in PUBLISHED_IDS_CALLERS:
                    self.refuse(
                        'published ids',
                        os.fsdecode(args[0]),
                        'Only the live catalogue checks read published IDs',
                    )
                return
        if self.allowed:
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
                if fingerprints_sources(sys._getframe(1)):
                    return
                owner = self.item.nodeid if self.item is not None else 'test collection or setup'
                self.refuse(
                    event,
                    absolute,
                    f'{owner}: live example {event} {absolute}; use the fixed input '
                    'or declare live_examples with a reason',
                )
                return

    def refuse(self, event: str, path: str, message: str) -> None:
        if not REPORT:
            raise LiveExampleAccessError(message)
        owner = self.item.nodeid if self.item is not None else 'test collection or setup'
        self.reads.setdefault((owner, os.path.relpath(path, ROOT)), event)

    def pytest_sessionstart(self, session: pytest.Session) -> None:  # noqa: ARG002
        sys.addaudithook(self.audit)
        self.enabled = True
        load = edi.Project.load

        def audited_load(directory):
            # The native reader opens its files outside Python's open event.
            sys.audit('edi.tests.Project.load', directory)
            return load(directory)

        self.patch.setattr(edi.Project, 'load', staticmethod(audited_load))

    @pytest.hookimpl(tryfirst=True)
    def pytest_sessionfinish(self, session: pytest.Session) -> None:
        self.enabled = False
        self.patch.undo()
        if not self.reads or session.config.option.collectonly:
            return
        name = f'live example guard: {len(self.reads)} reads in {PART}'
        lines = [f'{owner}: {event} {path}' for (owner, path), event in self.reads.items()]
        hook = session.config.hook
        location = (name, None, name)
        hook.pytest_runtest_logstart(nodeid=name, location=location)
        hook.pytest_runtest_logreport(
            report=pytest.TestReport(
                name, location, {}, 'failed', '\n'.join(lines), 'call', duration=0.0
            )
        )
        hook.pytest_runtest_logfinish(nodeid=name, location=location)
        if session.exitstatus in {pytest.ExitCode.OK, pytest.ExitCode.NO_TESTS_COLLECTED}:
            session.exitstatus = pytest.ExitCode.TESTS_FAILED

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
