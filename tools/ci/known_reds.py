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
NODE = re.compile(r'(?:(?:tests|docs)/[^:\r\n]+|app/tests/scan_save_tests\.cpp)::[^\r\n]+')
# A browser check of tools/ci/browser-checks.json, recorded as browser::<check> (outcomes.py run).
BROWSER_CHECKS = Path(__file__).with_name('browser-checks.json')
ISSUE = re.compile(r'https?://|\b[A-Z]+\d*-T\d+\b|#\d+|\bI-\d+\b', re.IGNORECASE)
# The edi issue that owns a red: its number, or a placeholder until the issue is filed.
ISSUE_KEY = re.compile(r'[1-9]\d*|pending-[a-z0-9-]+')
PLATFORMS = ('Linux', 'macOS', 'Windows', 'WebAssembly')
# How a listed failure looked (see KnownRed): one line of plain text, never a time limit.
IDENTITY = re.compile(r'[^\n]{1,300}')
# A test stopped at its time limit; such a failure is never a known red.
OUT_OF_TIME = 'OutOfTime'


def timed_out(error: str) -> bool:
    """Whether a failure is a time limit: OutOfTime or any exception named for a timeout."""
    kind = error.partition(' ')[0]
    return kind == OUT_OF_TIME or 'Timeout' in kind


# A browser check ends in one exit status, which cannot tell its own failure from a timeout, a
# crash or a missing prerequisite inside its driver; so no browser check is ever a known red.
# Where a Qt Quick test function failed, as its message says.
QML_LOCATION = re.compile(r'Loc: \[(?:.*?/)?((?:tests|docs)/[^()\]]+\(\d+\))\]')
# A Qt Quick function can emit several failed records before it returns.
ADDITIONAL_QML_FAILURE = 'Additional Qt failure:'
# The last line of a failure whose function was cut: its later data rows have no outcome.
CUT_QML_FAILURE = 'The function was cut before it ended.'
# The value lines of a failed Qt Quick comparison.
COMPARED = re.compile(r'\s*(?:Actual|Expected)\s*\(')
# A frame of a pytest traceback as the report prints it.
FRAME = re.compile(r'(?m)^(\S+\.py):(\d+): ')


def frame(frames: list[tuple[str, int]], test_file: str) -> str:
    """Where a test failed: its own file's last frame, else a conftest's, else the deepest."""
    for wanted in (lambda path: path == test_file, lambda path: Path(path).name == 'conftest.py'):
        found = [f'{path}:{line}' for path, line in frames if wanted(path)]
        if found:
            return found[-1]
    if not frames:
        return ''
    path, line = frames[-1]
    if Path(path).is_absolute():  # outside the repository: its folder and file, same everywhere
        path = '/'.join(Path(path).parts[-2:])
    return f'{path}:{line}'


def call_identity(excinfo, item) -> str:
    """A pytest failure's exception class and the frame it failed at, from the test root."""
    root = Path(str(item.config.rootpath))
    test_file = item.nodeid.partition('::')[0]
    frames = []
    for entry in excinfo.traceback:
        path = Path(str(entry.path))
        shown = path.relative_to(root).as_posix() if path.is_relative_to(root) else path.as_posix()
        frames.append((shown, entry.lineno + 1))
    return f'{excinfo.typename} {frame(frames, test_file)}'.strip()


def message_identity(test: str, message: str, error_class: str) -> str:
    """The identity call_identity gives, read back from a recorded failure message."""
    frames = [(path, int(line)) for path, line in FRAME.findall(message or '')]
    where = frame(frames, test.partition('::')[0])
    return f'{error_class} {where}'.strip() if where else ''


def qml_identity(message: str) -> str | None:
    """A Qt Quick failure's last file(line) and what the line before it says failed.

    That is the check's own wording up to its first value: digits become #, absolute paths
    <path>, and the text stops at the first `=`, `;`, `{` or `[`, so values that vary from run
    to run do not count.
    """
    lines = (message or '').splitlines()
    for index in range(len(lines) - 1, -1, -1):
        found = QML_LOCATION.search(lines[index])
        if found:
            # A comparison prints its Actual and Expected values between what failed and Loc.
            above = [line.strip() for line in lines[:index] if not COMPARED.match(line)]
            said = re.split(r'[=;{\[]', above[-1] if above else '')[0]
            said = re.sub(r'(?<![\w.])/[^\s\'"]+', '<path>', said)  # a runner's own folders vary
            return f'{found[1]} {re.sub(r"[0-9]+", "#", said)[:160].strip()}'.strip()
    return None


def row_matches(entry: KnownRed | None, row: dict) -> bool:
    """Whether a recorded failure is the entry's listed one, by what its producer saw."""
    if entry is None or row.get('outcome') != 'failed':
        return False
    message = row.get('message') or ''
    if '.qml::' in row.get('id', ''):
        return entry.matches('call', qml_identity(message), message)
    return entry.matches(row.get('phase', 'call'), row.get('error'), message)


# The CI checks a [[check]] entry may name, each read by its own check.
CHECKS = ('per-pr-audit',)
# Checks whose entries each list one finding, by the line the check reports for it, with its
# issue; any other finding of the check stays red (crysta's cppcheck and SIMD witness).
FINDING_CHECKS = ('cppcheck', 'browser-simd')


@dataclass(frozen=True)
class KnownRed:
    """One exact, time-limited test failure, and how it fails.

    `error` (a call) or `setup_error` (a setup) is what the failure looked like when it was listed:
    for pytest the exception class and the frame it failed at (the test file's last, else a
    conftest's, else the deepest), as `AssertionError tests/x.py:12`; for a Qt Quick function its
    `file(line)` and the message line before it, digits as `#`; a browser check has none. An
    entry matches only a failure that looks the same, so another failure of a listed test stays
    red; an entry without one matches none, and a time limit is never listed. `message_contains`
    can further restrict a shared assertion to the detailed failure it reports. A Qt Quick entry
    can require a single failure in the entire function.
    """

    owner: str
    reason: str
    expires: date
    platforms: tuple[str, ...]
    setup_error: str | None = None
    error: str | None = None
    message_contains: str | None = None
    single_failure: bool = False

    def matches(self, phase: str, error: str | None, message: str = '') -> bool:
        """Whether a failure of this phase with this identity is the listed one."""
        if not error or timed_out(error):
            return False
        if message.rstrip().endswith(CUT_QML_FAILURE):
            return False
        if self.message_contains and self.message_contains not in message:
            return False
        if self.single_failure and ADDITIONAL_QML_FAILURE in message:
            return False
        if self.setup_error is not None:
            return phase == 'setup' and error == self.setup_error
        return phase == 'call' and self.error is not None and error == self.error


def in_force(entries: dict, today: date | None = None) -> dict:
    """The entries before their expiry date; from then on an entry excuses nothing."""
    today = today or datetime.now(UTC).date()
    return {key: entry for key, entry in entries.items() if today < entry.expires}


def read(path: Path = LIST, *, today: date | None = None) -> dict[str, KnownRed]:
    """The entries in force. A malformed or duplicate entry refuses the whole list.

    An expired one is only left out: its own test turns red, and the other entries still hold.
    """
    document = tomllib.loads(path.read_text(encoding='utf-8'))
    if document.keys() - {'test', 'check'} or not isinstance(document.get('test', []), list):
        raise ValueError('expected a list of test entries')
    read_checks(path, today=today)
    read_findings(path, today=today)
    rows = document.get('test', [])
    found = read_rows(rows, today=today)
    # Every listed red is owned by an issue, so none stays listed with nobody tracking it.
    for row in rows:
        if 'issue' not in row:
            raise ValueError(f'{row["nodeid"]}: give the issue that owns this red')
    return in_force(found, today)


def node(nodeid: str) -> bool:
    """A test node id or browser::<check> for a known browser check."""
    check = nodeid.removeprefix('browser::')
    if check != nodeid:
        return check in json.loads(BROWSER_CHECKS.read_text(encoding='utf-8'))
    return bool(NODE.fullmatch(nodeid))


def read_rows(rows: list, *, today: date | None = None) -> dict[str, KnownRed]:
    """Validate test entries: exact node, owner, a reason with no issue link, an expiry."""
    today = today or datetime.now(UTC).date()
    found = {}
    for row in rows:
        fields = ('nodeid', 'owner', 'reason', 'expires', 'platforms')
        if not isinstance(row, dict) or set(row) - {
            'setup_error',
            'issue',
            'error',
            'message_contains',
            'single_failure',
        } != set(fields):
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
        if type(expires) is not date:
            raise ValueError(f'{nodeid}: expiry {expires!s} must be a UTC date')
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
        setup_error, error, message_contains = failure_identity(nodeid, row)
        single_failure = row.get('single_failure', False)
        if type(single_failure) is not bool or (
            single_failure and ('.qml::' not in nodeid or error is None or setup_error is not None)
        ):
            raise ValueError(f'{nodeid}: single_failure requires a Qt Quick call identity')
        found[nodeid] = KnownRed(
            owner,
            reason,
            expires,
            tuple(platforms),
            setup_error,
            error,
            message_contains,
            single_failure,
        )
    return found


def failure_identity(nodeid: str, row: dict) -> tuple[str | None, str | None, str | None]:
    """Check the recorded failure and any exact detail required alongside it."""
    setup_error = row.get('setup_error')
    error = row.get('error')
    for field, value in (('setup_error', setup_error), ('error', error)):
        if value is not None and not (isinstance(value, str) and IDENTITY.fullmatch(value)):
            raise ValueError(f'{nodeid}: {field} must be one line of how the test failed')
        if isinstance(value, str) and timed_out(value):
            raise ValueError(f'{nodeid}: a test stopped at its time limit is never a known red')
    if nodeid.startswith('browser::') and (error or setup_error) is not None:
        raise ValueError(f'{nodeid}: a browser check cannot tell its own failure apart')
    message_contains = row.get('message_contains')
    if message_contains is not None and not (
        (error or setup_error)
        and isinstance(message_contains, str)
        and message_contains.strip()
        and IDENTITY.fullmatch(message_contains)
    ):
        raise ValueError(
            f'{nodeid}: message_contains needs an exact failure identity and one line'
        )
    return setup_error, error, message_contains


def read_checks(path: Path = LIST, *, today: date | None = None) -> dict[str, KnownRed]:
    """The [[check]] entries: a CI check, not a test, red for a known reason until its expiry."""
    document = tomllib.loads(path.read_text(encoding='utf-8'))
    rows = document.get('check', [])
    if not isinstance(rows, list):
        raise ValueError('expected a list of check entries')  # noqa: TRY004 - callers catch ValueError
    found = {}
    for row in rows:
        if isinstance(row, dict) and row.get('check') in FINDING_CHECKS:
            continue  # read_findings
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
    return in_force(found, today)


def read_findings(path: Path = LIST, *, today: date | None = None) -> dict:
    """The [[check]] entries of FINDING_CHECKS: (check, finding) -> its entry, issue required."""
    document = tomllib.loads(path.read_text(encoding='utf-8'))
    found = {}
    for row in document.get('check', []):
        if not isinstance(row, dict) or row.get('check') not in FINDING_CHECKS:
            continue
        keys = {'check', 'owner', 'reason', 'expires', 'platforms', 'error', 'issue'}
        if set(row) != keys:
            raise ValueError(f'each {row["check"]} entry needs {", ".join(sorted(keys))}')
        key = (row['check'], row['error'])
        if not isinstance(row['error'], str) or not IDENTITY.fullmatch(row['error']):
            raise ValueError(f'{row["check"]}: error must be one line the check reports')
        if key in found:
            raise ValueError(f'duplicate {row["check"]} finding: {row["error"]!r}')
        test = {k: row[k] for k in ('owner', 'reason', 'expires', 'platforms', 'issue')}
        test['nodeid'] = f'tests/{row["check"]}::finding'
        found[key] = read_rows([test], today=today)[test['nodeid']]
    return in_force(found, today)


def listed_findings(check: str, path: Path = LIST) -> dict:
    """The listed findings of one check on this runner: the line it reports -> its entry."""
    platform = os.environ.get('RUNNER_OS')
    return {
        error: entry
        for (name, error), entry in read_findings(path).items()
        if name == check and platform in entry.platforms
    }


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
        # How each failed phase failed (call_identity), which an entry must name.
        self.errors: dict[tuple[str, str], str] = {}

    def pytest_runtest_makereport(self, item, call) -> None:
        """Note how a failed phase failed."""
        if call.excinfo is not None:
            self.errors[item.nodeid, call.when] = call_identity(call.excinfo, item)

    def matches(self, report) -> bool:
        """Match a failure whose phase and identity are the entry's."""
        entry = self.entries.get(report.nodeid)
        if entry is None or not report.failed:
            return False
        if str(report.longrepr).startswith('[XPASS(strict)]'):
            return False
        return entry.matches(
            report.when, self.errors.get((report.nodeid, report.when)), str(report.longrepr)
        )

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


def finding(argv: list[str]) -> int:
    """`finding LIST CHECK LINE`: 0 when LINE is a listed finding of CHECK on this runner."""
    path, check, line = Path(argv[0]), argv[1], argv[2]
    entry = listed_findings(check, path).get(line)
    if entry is None:
        print(f'NOT LISTED: {check}: {line}')
        return 1
    print(f'KNOWN RED: {check}: {line} — {entry.owner}, expires {entry.expires}: {entry.reason}')
    return 0


if __name__ == '__main__':
    try:
        if sys.argv[1:2] == ['finding'] and len(sys.argv) == 5:
            sys.exit(finding(sys.argv[2:]))
        active = read()
        listed = {
            row['nodeid']
            for row in tomllib.loads(LIST.read_text(encoding='utf-8')).get('test', [])
        }
        print(f'known reds: {len(active)} active entries, {len(listed - active.keys())} expired')
    except (ValueError, OSError) as error:
        sys.exit(f'known reds: {error}')
