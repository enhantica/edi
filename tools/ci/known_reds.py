# SPDX-License-Identifier: BSD-3-Clause
"""Validate the known-red list and report exact, already-known pytest failures."""

from __future__ import annotations

import json
import os
import re
import sys
import tomllib
from dataclasses import dataclass
from datetime import UTC, date, datetime, timedelta
from pathlib import Path

LIST = Path(__file__).with_name('known-reds.toml')
LONGEST = timedelta(days=30)
NODE = re.compile(r'(?:tests|docs)/[^:\r\n]+::[^\r\n]+')
# A browser check of tools/ci/browser-checks.json, recorded as browser::<check> (outcomes.py run).
BROWSER_CHECKS = Path(__file__).with_name('browser-checks.json')
ISSUE = re.compile(r'https?://|\b[A-Z]+\d*-T\d+\b|#\d+|\bI-\d+\b', re.IGNORECASE)
# The edi issue that owns a red: its number, or a placeholder until the issue is filed.
ISSUE_KEY = re.compile(r'[1-9]\d*|pending-[a-z0-9-]+')
PLATFORMS = ('Linux', 'macOS', 'Windows', 'WebAssembly')
# How a listed failure looked: an exception class, a Qt Quick file(line), or a browser exit.
IDENTITY = re.compile(r'[A-Za-z_][\w.]*|(?:tests|docs)/[^()\s]+\(\d+\)|exit \d+')
# Where a Qt Quick test function failed, as its message says.
QML_LOCATION = re.compile(r'Loc: \[(?:.*?/)?((?:tests|docs)/[^()\]]+\(\d+\))\]')


def qml_location(message: str) -> str | None:
    """The last file(line) a Qt Quick failure message names, relative to the repository."""
    found = QML_LOCATION.findall(message or '')
    return found[-1] if found else None


def row_matches(entry: KnownRed | None, row: dict) -> bool:
    """Whether a recorded failure is the entry's listed one, by what its producer saw."""
    if entry is None or row.get('outcome') != 'failed':
        return False
    if '.qml::' in row.get('id', ''):
        return entry.matches('call', qml_location(row.get('message', '')))
    return entry.matches(row.get('phase', 'call'), row.get('error'))


# The CI checks a [[check]] entry may name, each read by its own check.
CHECKS = ('per-pr-audit',)


@dataclass(frozen=True)
class KnownRed:
    """One exact, time-limited test failure, and how it fails.

    `error` is what the failure looked like when it was listed: the exception class of a pytest
    call, the `file(line)` a Qt Quick function failed at, or `exit N` for a browser check. An entry
    matches only a failure that looks the same, so another failure of a listed test stays red; an
    entry without it matches none.
    """

    owner: str
    reason: str
    expires: date
    platforms: tuple[str, ...]
    setup_error: str | None = None
    error: str | None = None

    def matches(self, phase: str, error: str | None) -> bool:
        """Whether a failure of this phase with this identity is the listed one."""
        if self.setup_error is not None:
            return phase == 'setup' and error == self.setup_error
        return phase == 'call' and self.error is not None and error == self.error


def read(path: Path = LIST, *, today: date | None = None) -> dict[str, KnownRed]:
    """Refuse malformed, duplicate or expired entries, even if a test is deselected."""
    document = tomllib.loads(path.read_text(encoding='utf-8'))
    if document.keys() - {'test', 'check'} or not isinstance(document.get('test', []), list):
        raise ValueError('expected a list of test entries')
    read_checks(path, today=today)
    rows = document.get('test', [])
    found = read_rows(rows, today=today)
    # Every listed red is owned by an issue, so none stays listed with nobody tracking it.
    for row in rows:
        if 'issue' not in row:
            raise ValueError(f'{row["nodeid"]}: give the issue that owns this red')
    return found


def node(nodeid: str) -> bool:
    """A pytest node id under tests/ or docs/, or browser::<check> for a known browser check."""
    check = nodeid.removeprefix('browser::')
    if check != nodeid:
        return check in json.loads(BROWSER_CHECKS.read_text(encoding='utf-8'))
    return bool(NODE.fullmatch(nodeid))


def read_rows(rows: list, *, today: date | None = None) -> dict[str, KnownRed]:
    """Validate test entries: exact node, owner, a reason with no issue link, a near expiry."""
    today = today or datetime.now(UTC).date()
    found = {}
    for row in rows:
        fields = ('nodeid', 'owner', 'reason', 'expires', 'platforms')
        if not isinstance(row, dict) or set(row) - {'setup_error', 'issue', 'error'} != set(
            fields
        ):
            raise ValueError('each test needs nodeid, owner, reason, expires and platforms')
        nodeid, owner, reason, expires, platforms = (row[key] for key in fields)
        if not isinstance(nodeid, str) or not node(nodeid) or nodeid in found:
            raise ValueError(f'invalid or duplicate test node id: {nodeid!r}')
        if not all(
            isinstance(value, str) and value.strip() for value in (owner, reason)
        ) or ISSUE.search(reason):
            raise ValueError(
                f'{nodeid}: give the owner and describe the failure without an issue reference'
            )
        if type(expires) is not date or today >= expires:
            raise ValueError(f'{nodeid}: expiry {expires!s} must be a future UTC date')
        if expires - today > LONGEST:
            raise ValueError(f'{nodeid}: expiry {expires!s} is over {LONGEST.days} days ahead')
        if (
            not isinstance(platforms, list)
            or not platforms
            or any(platform not in PLATFORMS for platform in platforms)
            or len(platforms) != len(set(platforms))
        ):
            raise ValueError(f'{nodeid}: give distinct platforms from {", ".join(PLATFORMS)}')
        issue = row.get('issue')
        if issue is not None and not (isinstance(issue, str) and ISSUE_KEY.fullmatch(issue)):
            raise ValueError(f'{nodeid}: issue must be an edi issue number or pending-<name>')
        setup_error = row.get('setup_error')
        if setup_error is not None and (
            not isinstance(setup_error, str) or not setup_error.isidentifier()
        ):
            raise ValueError(f'{nodeid}: setup_error must be an exception class name')
        error = row.get('error')
        if error is not None and not (isinstance(error, str) and IDENTITY.fullmatch(error)):
            raise ValueError(f'{nodeid}: error must be an exception class, a file(line) or exit N')
        found[nodeid] = KnownRed(owner, reason, expires, tuple(platforms), setup_error, error)
    return found


def read_checks(path: Path = LIST, *, today: date | None = None) -> dict[str, KnownRed]:
    """The [[check]] entries: a CI check, not a test, red for a known reason until its expiry."""
    document = tomllib.loads(path.read_text(encoding='utf-8'))
    rows = document.get('check', [])
    if not isinstance(rows, list):
        raise ValueError('expected a list of check entries')  # noqa: TRY004 - callers catch ValueError
    found = {}
    for row in rows:
        if not isinstance(row, dict) or set(row) != {
            'check',
            'owner',
            'reason',
            'expires',
            'platforms',
        }:
            raise ValueError('each check needs check, owner, reason, expires and platforms')
        name = row['check']
        if name not in CHECKS or name in found:
            raise ValueError(f'unknown or duplicate check: {name!r}; known: {", ".join(CHECKS)}')
        test = {
            **{key: row[key] for key in row if key != 'check'},
            'nodeid': f'tests/{name}::check',
        }
        found[name] = read_rows([test], today=today)[f'tests/{name}::check']
    return found


class Reporter:
    """Keep normal failure reports, changing only a known-only pytest exit code."""

    def __init__(self, entries: dict[str, KnownRed], *, adjust_exit: bool = True) -> None:
        self.entries = entries
        self.adjust_exit = adjust_exit
        self.known = {}
        self.new = False
        self.unlisted: list[str] = []
        self.finished = 0
        self.called = False
        # The exception class of each failed phase; crysta's own plugin puts it on the report.
        self.errors: dict[tuple[str, str], str] = {}

    def pytest_runtest_makereport(self, item, call) -> None:
        """Note the exception class of a failed phase, which an entry must name."""
        if call.excinfo is not None:
            self.errors[item.nodeid, call.when] = call.excinfo.typename

    def matches(self, report) -> bool:
        """Match a failure whose phase and exception class are the entry's."""
        entry = self.entries.get(report.nodeid)
        if entry is None or not report.failed:
            return False
        if str(report.longrepr).startswith('[XPASS(strict)]'):
            return False
        error = getattr(report, 'crysta_error', None) or self.errors.get((
            report.nodeid,
            report.when,
        ))
        return entry.matches(report.when, error)

    def pytest_runtest_logreport(self, report) -> None:
        """Record failures and check that every selected case reached teardown."""
        if report.when == 'call':
            self.called = True
        elif report.when == 'teardown':
            self.finished += 1
        if not report.failed:
            return
        if self.matches(report):
            self.known[report.nodeid] = self.entries[report.nodeid]
        else:
            self.new = True
            self.unlisted.append(f'{report.nodeid} ({report.when})')

    def pytest_collectreport(self, report) -> None:
        """Collection errors are always red."""
        if report.failed:
            self.new = True
            self.unlisted.append(f'{report.nodeid} (collection)')

    def known_only(self) -> bool:
        """A session with a recorded failure, a test body, and no unknown failure."""
        return bool(self.known and self.called and not self.new)

    def pytest_sessionfinish(self, session, exitstatus) -> None:
        """Publish the known outcomes before setting the final exit code."""
        if not self.known:
            return
        lines = []
        for nodeid, entry in sorted(self.known.items()):
            label = 'KNOWN RED (setup)' if entry.setup_error else 'KNOWN RED'
            lines.append(
                f'{label}: {nodeid} — {entry.owner}, expires {entry.expires}: {entry.reason}'
            )
        if self.new:
            # Listed failures stay red here: the part also failed where nothing is listed.
            lines.append(
                f'KNOWN RED does not turn this part green: {len(self.known)} listed, '
                f'{len(self.unlisted)} not listed'
            )
            lines.extend(f'NOT LISTED: {failure}' for failure in self.unlisted)
        for line in lines:
            print(line)
        summary = os.environ.get('GITHUB_STEP_SUMMARY')
        if summary:
            with Path(summary).open('a', encoding='utf-8') as output:
                output.write(
                    '\n### Known test failures\n\n'
                    + '\n'.join(f'- {line}' for line in lines)
                    + '\n'
                )
        if (
            self.adjust_exit
            and exitstatus == 1
            and self.known_only()
            and self.finished == session.testscollected
        ):
            session.exitstatus = 0


def for_runner(entries: dict[str, KnownRed], *, adjust_exit: bool = True) -> Reporter:
    """Select the exact registry entries enabled for this runner."""
    platform = (
        'WebAssembly'
        if os.environ.get('GITHUB_JOB') == 'test-webassembly'
        else os.environ.get('RUNNER_OS')
    )
    return Reporter(
        {nodeid: entry for nodeid, entry in entries.items() if platform in entry.platforms},
        adjust_exit=adjust_exit,
    )


def pytest_configure(config) -> None:
    """Load only in jobs that select the known-red policy."""
    import pytest  # noqa: PLC0415 - validating the TOML needs only the standard library

    if os.environ.get('PYTEST_PLUGINS') == __name__:
        os.environ.pop('PYTEST_PLUGINS')

    try:
        config.pluginmanager.register(for_runner(read()))
    except (ValueError, OSError) as exc:
        raise pytest.UsageError(f'known reds: {exc}') from exc


if __name__ == '__main__':
    try:
        print(f'known reds: {len(read())} active entries')
    except (ValueError, OSError) as error:
        sys.exit(f'known reds: {error}')
