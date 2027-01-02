# SPDX-License-Identifier: BSD-3-Clause
"""Record what happened to every test, so that a part which is cut short still reports (ADR-0147).

    python3 tools/ci/outcomes.py clock MINUTES            EDI_JOB_DEADLINE=... for $GITHUB_ENV
    python3 tools/ci/outcomes.py checks CADENCE FILE      list the browser checks for a build job
    python3 tools/ci/outcomes.py run CHECK -- COMMAND...  run one of those checks and record it
    python3 tools/ci/outcomes.py result CHECK STATUS SECONDS  record one that a script ran itself
    python3 tools/ci/outcomes.py demo-parts FILE          list the demo's parts for a build job
    python3 tools/ci/outcomes.py demo PART -- COMMAND...  play one of them and record it
    python3 tools/ci/outcomes.py qt-list BINARY [--companion-suites] [SELECTOR...]
    python3 tools/ci/outcomes.py qt-run BINARY [ARG...]       stream the listed program's results

A part writes one JSON line when a test starts and one when it ends, to a file of its own under
$EDI_OUTCOMES. Report compares those files with the list the platform's build job made. A Python or
Qt part first writes the names of the tests it is going to run. One that is stopped writes each
test it did not reach as `not run`; Report does so for a part that could not.
pytest loads this file as a plugin (`-p tools.ci.outcomes`); the Qt, C++, lesson and browser
drivers write the same lines. With EDI_TEST_LIST the plugin lists the collected tests instead.

$EDI_OUTCOMES, $EDI_OUTCOME_PART and $EDI_TEST_LIST are read once and removed, so a pytest that a
test starts records nothing.
"""

from __future__ import annotations

import contextlib
import functools
import json
import os
import re
import signal
import subprocess
import sys
import tempfile
import threading
import time
import types
from pathlib import Path

# A failed test's text is cut to its end, where the error is.
MESSAGE = 4000
# Where a test program that a signal ends leaves its stack (app/tests/crash_stack.cpp).
STACKS = 'EDI_CRASH_STACKS'
# Minutes left for the uploads after the tests stop, and for the running test to end by itself.
RESERVE = 5
GRACE = 3
# One test's limit in a job with a time limit (EDI_TEST_MINUTES overrides it), or twice its
# recorded time when that is longer: a test past it fails with its stack, and the part goes on with
# the next test. It starts once the test's setup is done. The setup has a limit of its own
# (EDI_SETUP_MINUTES), so a fixture that hangs fails its test by name instead of holding the job to
# its deadline; a shared fixture that failed fails the later tests that use it at once.
TEST_MINUTES = 10
SETUP_MINUTES = 10
# A test listed as a known red on this platform is expected to fail, so it gets less time before
# that: a hang in it would otherwise cost its part ten minutes. A setup may be shared by a whole
# file, and its failure then fails every test there, so the setup gets the shorter limit only when
# every collected test of its file is listed with a setup error here.
KNOWN_RED_MINUTES = 2
SHORT_SETUP: set[str] = set()
# Minutes for a shared set-up that runs a whole file's programs once, four at a time, and is known
# to take longer than the limits above. The limit of each test stays.
LONG_SETUP = {
    # Every project of the app and the test folders, about ten minutes on four cores.
    'tests/integration/app/test_e04_t1_runtime_escapes.py': 15,
    # Linux, 28 December 2026: 68 completed projects, 2253 s total or 9.5 min on four workers.
    'tests/integration/app/test_e04_t1_projects.py': 15,
    # Every tutorial walked to its end: not done in 18 minutes, and never measured to the end.
    'tests/system/py/test_required_tutorial_replays.py': 60,
    # 28 programs, about two minutes.
    'tests/integration/app/test_shared_pattern_chart.py': 6,
}
# On macOS alone, whose test parts have 240 minutes; the Linux parts have 30, so a limit this long
# would never act there. Measured on 26 December 2026: 25.5 to 26.1 minutes on the three macOS
# parts.
LONG_SETUP_MACOS = {
    'tests/integration/app/test_e04_t1_projects.py': 45,
    'tests/integration/app/test_e04_t1_runtime_escapes.py': 45,
    # Either scan file may be the first consumer of the same session-scoped build.
    # The Mac build has 1619 steps. The Linux link alone took 22m20s in job 161733154431.
    'tests/system/py/test_scan_app_execution.py': 45,
    'tests/system/py/test_scan_accident_paths.py': 45,
}
CHECKS = Path(__file__).with_name('browser-checks.json')
DURATIONS = Path(__file__).with_name('app-durations.json')
SHARDS = Path(__file__).with_name('ci-shards.json')
RUNTIMES = Path(__file__).resolve().parents[2] / 'tests/per-pr-runtimes.tsv'


def platform() -> str:
    """The platform these tests ran for: the browser's jobs run on Linux."""
    return os.environ.get('EDI_OUTCOME_PLATFORM') or os.environ.get('RUNNER_OS') or 'local'


def seconds_left() -> float | None:
    """Until the tests of this job must stop, or None without a job limit."""
    deadline = os.environ.get('EDI_JOB_DEADLINE')
    return float(deadline) - time.time() if deadline else None


def source() -> object | None:
    """The lines of crysta's source when the job holds them (tools/ci/source_lists.py)."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import source_lists  # noqa: PLC0415 - beside this script

    return source_lists.Source() if source_lists.LINES in os.environ else None


class Writer:
    """One part's file: a line naming the part, then a line for each start and each outcome."""

    def __init__(self, folder: str | Path, part: str, *, resume: bool = False) -> None:
        self.lock, self.known = threading.Lock(), source()
        self.waiting: dict[str, None] = {}  # planned, and neither started nor ended yet
        path = self.path = Path(folder) / f'{re.sub(r"[^A-Za-z0-9]+", "-", part)}.jsonl'
        path.parent.mkdir(parents=True, exist_ok=True)
        if resume and path.is_file():
            self.file = path.open('a', encoding='utf-8', newline='\n')
            return
        self.file = path.open('w', encoding='utf-8', newline='\n')
        attempt = int(os.environ.get('GITHUB_RUN_ATTEMPT', '1'))
        # The runner and the time name the job execution that wrote the record (run_report.bind).
        written = time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime())
        head = {'platform': platform(), 'part': part, 'attempt': attempt, 'written': written}
        self.write({**head, 'runner': os.environ.get('RUNNER_NAME')})

    def shown(self, message: str) -> str:
        """The text without crysta source lines. One of them would cost the whole record."""
        if self.known is None:
            return message
        return '\n'.join(
            '[source line withheld]' if self.known.quoted_in_line(line.encode()) else line
            for line in message.splitlines()
        )

    def write(self, row: dict) -> None:
        with self.lock:
            self.file.write(json.dumps(row, ensure_ascii=False) + '\n')
            self.file.flush()

    def start(self, test: str) -> None:
        self.waiting.pop(test, None)
        self.write({'start': test})

    def end(
        self,
        test: str,
        outcome: str,
        duration: float,
        message: str = '',
        *,
        phase: str = '',
        error: str = '',
    ) -> None:
        """Record an outcome; a failure names its phase and what it raised, for the known reds."""
        self.waiting.pop(test, None)
        message = self.shown(message.strip()[-MESSAGE:])
        row = {'id': test, 'outcome': outcome, 'duration': round(duration, 3), 'message': message}
        if phase:
            row['phase'] = phase
        if error:
            row['error'] = error
        self.write(row)

    def plan(self, tests: list[str]) -> None:
        """Name the tests this part is going to run, before it runs any."""
        self.waiting = dict.fromkeys(tests)
        self.write({'plan': tests})

    def rest(self) -> list[str]:
        """Record each planned test that was not reached as `not run`, print and return them."""
        left = seconds_left()
        late = left is not None and left <= 0
        why = 'the job reached its time limit' if late else 'its part ended'
        tests, self.waiting = list(self.waiting), {}
        for test in tests:
            self.write(not_run(test, why))
            print(f'not run: {test}')
        if tests:
            print(f'outcomes: {len(tests)} tests not run, {why} before them', flush=True)
        return tests


def not_run(test: str, why: str) -> dict:
    """The record of a test that its part did not reach."""
    message = f'not run: {why} before this test'
    return {'id': test, 'outcome': 'not run', 'duration': None, 'message': message}


def writer(part: str) -> Writer | None:
    """The file of this part when the run keeps outcomes."""
    folder = os.environ.get('EDI_OUTCOMES')
    return Writer(folder, part) if folder else None


def read(path: Path) -> dict:
    """One part's record. A test that started and never ended has the outcome `unfinished`."""
    part, outcomes = None, {}
    for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
        try:
            row = json.loads(line)
        except ValueError:  # the machine stopped while it wrote this line
            break
        if part is None:
            part = {key: row[key] for key in ('platform', 'part', 'attempt')}
            part |= {key: row.get(key) for key in ('runner', 'written')}
        elif 'plan' in row:
            part['plan'] = row['plan']
        elif {'qt_list', 'qt_inventory', 'qt_begin', 'qt_end'} & row.keys():
            part.setdefault('qt', {}).update(row)
        elif 'start' in row:
            test = row['start']
            outcomes[test] = {
                'id': test,
                'outcome': 'unfinished',
                'duration': None,
                'message': 'the part stopped while this test ran',
            }
        else:
            if row['id'] in outcomes and 'qt' in part:
                part['qt']['duplicate'] = row['id']
            outcomes[row['id']] = row
    if part is None:
        raise ValueError(f'{path}: no part named')
    return {**part, 'outcomes': list(outcomes.values())}


def append_list(target: str | Path, part: str, rows: list[tuple[str, bool]]) -> None:
    """Add a group's tests to the build job's list: each id, and whether it applies here."""
    path = Path(target)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('a', encoding='utf-8', newline='\n') as output:
        for test, applicable in rows:
            row = {'id': test, 'platform': platform(), 'part': part, 'applicable': applicable}
            output.write(json.dumps(row, ensure_ascii=False) + '\n')


class Lister:
    """Write the collected tests, and fail on a file that cannot be collected."""

    def __init__(self, target: str, part: str) -> None:
        self.target, self.part, self.skipped = target, part, []

    def pytest_collectreport(self, report) -> None:
        # A file that skips itself has no tests to list. Report names them from another platform.
        if report.skipped:
            self.skipped.append(report.nodeid)

    def pytest_collection_finish(self, session) -> None:
        from _pytest.skipping import evaluate_skip_marks  # noqa: PLC0415, PLC2701

        rows = [(test, False) for test in self.skipped]
        for item in session.items:
            try:
                skipped = evaluate_skip_marks(item) is not None
            except Exception:  # noqa: BLE001 - the run reports a condition that cannot be read
                skipped = False
            rows.append((item.nodeid, not skipped))
        append_list(self.target, self.part, rows)
        print(f'outcomes: listed {len(rows)} tests of {self.part}')


@functools.cache
def recorded() -> dict[str, float]:
    """Each test's longest recorded seconds: the app tests' timings and the per-PR runtimes."""
    found: dict[str, float] = {}
    try:
        for timings in json.loads(DURATIONS.read_text(encoding='utf-8'))['seconds'].values():
            for nodeid, seconds in timings.items():
                found[nodeid] = max(found.get(nodeid, 0.0), float(seconds))
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        pass
    try:
        lines = RUNTIMES.read_text(encoding='utf-8').splitlines()
    except OSError:
        lines = []
    for line in lines:
        seconds, _, nodeid = line.partition('\t')
        try:
            found[nodeid] = max(found.get(nodeid, 0.0), float(seconds))
        except ValueError:
            continue
    return found


@functools.cache
def known_here() -> dict[str, str | None]:
    """The known reds of this platform, each with the setup error its entry names, if any."""
    return {test: red.setup_error for test, red in known_entries().items()}


def registry() -> types.ModuleType:
    """The known_reds module, from the repository or beside this script."""
    try:
        from tools.ci import known_reds  # noqa: PLC0415 - only for runs that record outcomes
    except ImportError:
        import known_reds  # noqa: PLC0415 - run as a script beside it
    return known_reds


@functools.cache
def known_entries() -> dict:
    """The known reds of this platform, whole."""
    try:
        entries = registry().read()
    except (OSError, ValueError):
        return {}
    here = platform()
    return {test: red for test, red in entries.items() if here in red.platforms}


def test_minutes(nodeid: str) -> float:
    """How long one test may run, setup not counted."""
    minutes = float(os.environ.get('EDI_TEST_MINUTES', TEST_MINUTES))
    if nodeid in known_here():
        # Its recorded time is often that of a hang, so it does not lengthen the limit.
        return min(minutes, KNOWN_RED_MINUTES)
    return max(minutes, 2 * recorded().get(nodeid, 0.0) / 60)


def setup_minutes(nodeid: str) -> float:
    """How long one test's setup may run."""
    minutes = float(os.environ.get('EDI_SETUP_MINUTES', SETUP_MINUTES))
    long = LONG_SETUP | LONG_SETUP_MACOS if platform() == 'macOS' else LONG_SETUP
    if own := long.get(nodeid.partition('::')[0]):
        return own
    if nodeid.partition('::')[0] in SHORT_SETUP:
        return min(minutes, KNOWN_RED_MINUTES)
    if nodeid in known_here():
        return minutes
    return max(minutes, 2 * recorded().get(nodeid, 0.0) / 60)


def ages() -> dict[int, list[tuple[int, float]]]:
    """Each process's children with their ages in seconds, from /proc or ps."""
    children: dict[int, list[tuple[int, float]]] = {}
    proc = Path('/proc')
    if (proc / 'uptime').is_file():
        uptime = float((proc / 'uptime').read_text().split()[0])
        ticks = os.sysconf('SC_CLK_TCK')
        for entry in proc.iterdir():
            if not entry.name.isdigit():
                continue
            with contextlib.suppress(OSError, ValueError, IndexError):
                # The command name in brackets may hold spaces; the fields after it do not.
                fields = (entry / 'stat').read_text().rpartition(')')[2].split()
                age = uptime - int(fields[19]) / ticks
                children.setdefault(int(fields[1]), []).append((int(entry.name), age))
        return children
    table = subprocess.run(
        ['ps', '-A', '-o', 'pid=', '-o', 'ppid=', '-o', 'etime='],
        capture_output=True,
        text=True,
        timeout=30,
        check=True,
    ).stdout
    for line in table.splitlines():
        pid, ppid, elapsed = line.split()
        days, _, clock = elapsed.rpartition('-')
        seconds = 0.0
        for part in clock.split(':'):
            seconds = seconds * 60 + int(part)
        children.setdefault(int(ppid), []).append((int(pid), seconds + 86400 * int(days or 0)))
    return children


def younger(seconds: float) -> set[int]:
    """Processes below this one started in the last `seconds`; none where that cannot be read."""
    try:
        children = ages()
    except Exception:  # noqa: BLE001 - a test may have replaced subprocess; kill nothing then
        return set()
    found, todo = set(), [os.getpid()]
    while todo:
        for child, age in children.get(todo.pop(), []):
            todo.append(child)
            if age <= seconds:
                found.add(child)
    return found


class OutOfTime(Exception):  # noqa: N818 - its name is how a known red tells it apart
    """A test or its setup ran past its limit; known_reds never lists this failure."""


def limit(minutes: float, what: str) -> None:
    """Fail a test or its setup past its limit; only POSIX's main thread can take the alarm."""
    left = seconds_left()
    if left is None or not hasattr(signal, 'SIGALRM'):
        return
    if threading.current_thread() is not threading.main_thread():
        return
    started = time.monotonic()

    def over(_signum, _frame) -> None:
        # A build or app the test started would keep running beside the next tests. Processes
        # started before the test, such as a shared fixture's, stay.
        for pid in younger(time.monotonic() - started + 1):
            with contextlib.suppress(OSError):
                os.kill(pid, signal.SIGKILL)
        raise OutOfTime(f'outcomes: {what} ran past its {minutes:g}-minute limit')

    signal.signal(signal.SIGALRM, over)
    signal.setitimer(signal.ITIMER_REAL, max(min(minutes * 60, left + GRACE * 60), 1))


def crash_stacks(folder: str | Path) -> str:
    """The stacks that crashed test programs left in this folder, which this empties.

    The innermost frames come first and say the most, so each stack is cut at its end.
    """
    stacks = []
    for file in sorted(Path(folder).glob('crash-*.txt')):
        text = file.read_text(encoding='utf-8', errors='replace')
        file.unlink()
        # The bare addresses are for a program that ended before it had written the names.
        bare, _, names = text.partition('\nNamed:\n')
        if names.endswith('End of the stack\n'):
            text = f'{bare.partition("\n#0 ")[0]}\n{names}'
        shown = ''.join(f'{line[:200]}\n' for line in text.splitlines() if line)
        stacks.append(shown[: MESSAGE // 2].rpartition('\n')[0])
    return '\n'.join(stacks)


class Recorder:
    """Write each test's start and outcome, print a failure at once, and stop in time."""

    def __init__(self, config, target: Writer) -> None:
        self.config, self.target = config, target
        self.reports: dict[str, list] = {}
        self.errors: dict[tuple[str, str], str] = {}
        self.timers: list[threading.Timer] = []
        self.late = False
        self.stacks = tempfile.TemporaryDirectory(prefix='edi-crash-stacks-')
        os.environ[STACKS] = self.stacks.name

    def pytest_runtest_makereport(self, item, call) -> None:
        if call.excinfo is not None:
            self.errors[item.nodeid, call.when] = registry().call_identity(call.excinfo, item)

    def pytest_sessionstart(self, session) -> None:
        left = seconds_left()
        if left is None:
            return
        if left <= 0:
            # A later session of the step starts none of its tests: the uploads keep their time.
            self.late = True
            return

        def stop() -> None:
            session.shouldstop = 'the job is about to reach its time limit'

        def leave() -> None:
            import faulthandler  # noqa: PLC0415

            self.target.rest()
            # os._exit skips Python's buffers and pytest's capture: hand back the job's own output
            # and write out what the running test printed, or the log loses all of it.
            capture = self.config.pluginmanager.getplugin('capturemanager')
            with contextlib.suppress(Exception):
                capture.suspend_global_capture(in_=False)
                out, err = capture.read_global_capture()
                sys.stdout.write(out)
                sys.stderr.write(err)
            for stream in (sys.stdout, sys.stderr, sys.__stdout__, sys.__stderr__):
                with contextlib.suppress(AttributeError, OSError, ValueError):
                    stream.flush()
            faulthandler.dump_traceback(file=sys.__stderr__)
            print(
                'outcomes: the running test did not end in time', file=sys.__stderr__, flush=True
            )
            os._exit(2)

        for delay, action in ((left, stop), (left + GRACE * 60, leave)):
            timer = threading.Timer(max(delay, 0), action)
            timer.daemon = True
            timer.start()
            self.timers.append(timer)

    @staticmethod
    def pytest_collection_modifyitems(items: list) -> None:
        files: dict[str, bool] = {}
        for item in items:
            path = item.nodeid.partition('::')[0]
            files[path] = files.get(path, True) and known_here().get(item.nodeid) is not None
        SHORT_SETUP.clear()
        SHORT_SETUP.update(path for path, every in files.items() if every)

    def pytest_collection_finish(self, session) -> None:
        # After every plugin has chosen this part's tests.
        self.target.plan([item.nodeid for item in session.items])
        if self.late and session.items:
            session.config.hook.pytest_deselected(items=list(session.items))
            print(f'outcomes: the job is out of time; {len(session.items)} tests not started')
            session.items.clear()

    def pytest_sessionfinish(self, session) -> None:
        for timer in self.timers:
            timer.cancel()
        if self.target.rest() or self.late:
            session.exitstatus = 2

    def pytest_runtest_logstart(self, nodeid: str) -> None:
        self.reports[nodeid] = []
        self.target.start(nodeid)
        limit(setup_minutes(nodeid), f'the setup of {nodeid}')

    def pytest_runtest_logreport(self, report) -> None:
        self.reports.setdefault(report.nodeid, []).append(report)
        if report.when == 'setup' and report.passed:
            limit(test_minutes(report.nodeid), report.nodeid)
        terminal = self.config.pluginmanager.get_plugin('terminalreporter')
        if report.failed and terminal is not None:
            text = '\n'.join(report.longreprtext.splitlines()[-30:])
            terminal.write_line(f'\nfailed now: {report.nodeid} ({report.when})\n{text}')

    def pytest_runtest_logfinish(self, nodeid: str) -> None:
        if hasattr(signal, 'SIGALRM') and threading.current_thread() is threading.main_thread():
            signal.setitimer(signal.ITIMER_REAL, 0)
        reports = self.reports.pop(nodeid, [])
        outcome, message = verdict(reports)
        stacks = crash_stacks(self.stacks.name)
        if stacks and outcome == 'failed':
            message = f'{message}\n{stacks}'
            if terminal := self.config.pluginmanager.get_plugin('terminalreporter'):
                terminal.write_line(f'\nthe stack of a program that crashed in {nodeid}\n{stacks}')
        first = next((r for r in reports if r.failed), None)
        phase = first.when if first else ''
        error = self.errors.get((nodeid, phase), '') if first else ''
        for key in [key for key in self.errors if key[0] == nodeid]:
            del self.errors[key]
        seconds = sum(r.duration for r in reports)
        self.target.end(nodeid, outcome, seconds, message, phase=phase, error=error)


def verdict(reports: list) -> tuple[str, str]:
    """One outcome of a test's setup, call and teardown. An expected failure is a pass."""
    if failed := [r for r in reports if r.failed]:
        return 'failed', '\n'.join(f'{r.when}: {r.longreprtext}' for r in failed)
    for report in reports:
        if report.skipped and not hasattr(report, 'wasxfail'):
            reason = report.longrepr
            return 'skipped', str(reason[2] if isinstance(reason, tuple) else reason)
    if not reports or reports[-1].when != 'teardown':
        return 'unfinished', 'the test has no teardown report'
    return 'passed', ''


def pytest_configure(config) -> None:
    """List or record, as the step asks. A local run does neither."""
    part = os.environ.pop('EDI_OUTCOME_PART', '')
    listed, folder = os.environ.pop('EDI_TEST_LIST', ''), os.environ.pop('EDI_OUTCOMES', '')
    if missing := os.environ.pop('EDI_NOT_PREPARED', '').split():
        from tools.ci import not_prepared  # noqa: PLC0415 - it needs pytest

        config.pluginmanager.register(not_prepared.NotPrepared(missing))
    if not (listed or folder):
        return
    if not part:
        import pytest  # noqa: PLC0415

        raise pytest.UsageError('outcomes: EDI_OUTCOME_PART names no part')
    if listed:
        config.pluginmanager.register(Lister(listed, part))
    else:
        config.pluginmanager.register(Recorder(config, Writer(folder, part)))


def browser_check(check: str) -> tuple[Writer | None, str]:
    """Start the record of a browser check that has one result, its exit status."""
    if check not in json.loads(CHECKS.read_text(encoding='utf-8')):
        raise SystemExit(f'outcomes: {check} is not in {CHECKS.name}')
    target, test = writer(f'browser {check}'), f'browser::{check}'
    if target:
        target.start(test)
    return target, test


def finish_check(target: Writer | None, test: str, status: int, seconds: float) -> None:
    """Record how the check ended."""
    if target:
        outcome, why = ('failed', f'exited {status}') if status else ('passed', '')
        error = f'exit {status}' if status else ''
        target.end(test, outcome, seconds, why, phase='call' if status else '', error=error)


def run_check(check: str, command: list[str]) -> int:
    """Run a browser check and record it; one listed as a known red here does not stop the job."""
    target, test = browser_check(check)
    began = time.monotonic()
    status = subprocess.run(command, check=False).returncode
    finish_check(target, test, status, time.monotonic() - began)
    return stops(test, status)


def demo_tests() -> list[str]:
    """The demo's parts (app-ui-test.sh), one unit of the shard table each."""
    units = json.loads(SHARDS.read_text(encoding='utf-8'))['units']
    return [f'app demo::part {name[9:]}' for name in units if name.startswith('app_demo_')]


def run_demo(part: str, command: list[str]) -> int:
    """Play one part of the demo and record how it ended."""
    test = f'app demo::part {part}'
    if test not in demo_tests():
        raise SystemExit(f'outcomes: the demo has no part {part}')
    target = writer(f'app demo {part}')
    if target:
        target.start(test)
    began = time.monotonic()
    status = subprocess.run(command, check=False).returncode
    finish_check(target, test, status, time.monotonic() - began)
    return status


def stops(test: str, status: int) -> int:
    """The check's exit status for the job: 0 for a known red here."""
    entry = known_entries().get(test)
    if status and entry is not None and entry.matches('call', f'exit {status}'):
        print(f'outcomes: {test} failed as listed and is a known red on {platform()}', flush=True)
        return 0
    return status


# Qt's -datatags includes the suite, function and optional exact tag even when initTestCase fails.
# -v1 announces the function before its first row and then emits the normal result for each row.
QT_NAME = r'\w+(?:::\w+)+'
QT_TAG = re.compile(r'^(\w+(?:::\w+)*) (\w+)(?: (.*))?$')
QT_ENTER = re.compile(rf'^INFO\s*: ({QT_NAME})\(\) entering$')
QT_RESULT = re.compile(rf'^(PASS|FAIL!|SKIP|XPASS|BPASS|BFAIL)\s*: ({QT_NAME})\((.*)$')
QT_STATUS = {'PASS': 'passed', 'BPASS': 'passed', 'SKIP': 'skipped', 'BFAIL': 'skipped'}


def qt_writer(binary: str, *, resume: bool = False) -> Writer | None:
    folder, part = os.environ.get('EDI_OUTCOMES'), os.environ.get('EDI_OUTCOME_PART')
    if not folder or not part:
        return None
    number = os.environ.get('EDI_OUTCOME_START', '1')
    return Writer(folder, f'{part} {Path(binary).name} start {number}', resume=resume)


def qt_listing(
    binary: str, arguments: list[str], selectors: list[str]
) -> tuple[list[str], list[str]]:
    result = subprocess.run(
        [binary, *arguments, '-datatags'], check=True, stdout=subprocess.PIPE, text=True
    )
    selected = set(selectors)
    found, matched, inventory = [], set(), []
    for line in result.stdout.splitlines():
        if match := QT_TAG.fullmatch(line):
            suite, function, tag = match.groups()
            selector = f'{function}:{tag}' if tag else function
            case = f'{suite}::{function}' + (f'[{tag}]' if tag else '')
            inventory.append(case)
            if not selected or function in selected or selector in selected:
                found.append(case)
                matched.update((function, selector))
    if not found or selected - matched:
        raise ValueError(
            f'{binary}: no Qt data tags for {sorted(selected - matched) or "the suite"}'
        )
    return found, inventory


def qt_list(binary: str, selectors: list[str]) -> int:
    target = qt_writer(binary)
    if not target:
        return 0
    with target.file:
        companion = selectors[:1] == ['--companion-suites']
        mode = os.environ.get('EDI_OUTCOME_QT_INVENTORY')
        try:
            plan, required = (
                qt_listing(binary, selectors, [])
                if companion
                else qt_listing(binary, [], selectors)
            )
            if mode == 'companions':
                required += qt_listing(binary, ['--companion-suites'], [])[0]
        except (OSError, ValueError, subprocess.CalledProcessError) as error:
            print(f'outcomes: {error}', file=sys.stderr)
            target.write({'qt_list': []})
            return 1
        record = {'qt_list': plan}
        if not selectors or mode:
            record['qt_inventory'] = required
        target.write(record)
    return 0


def stop_in_time(process: subprocess.Popen) -> threading.Event:
    """End the program when the tests of this job must stop; the event says that this happened."""
    cut = threading.Event()

    def stop() -> None:
        if process.poll() is None:
            cut.set()
            process.kill()

    left = seconds_left()
    if left is not None:
        timer = threading.Timer(max(left, 0), stop)
        timer.daemon = True
        timer.start()
    return cut


def reported_case(function: str, tail: str, planned: list[str]) -> tuple[str, str]:
    """The case and the message of a result line, from the text after its opening parenthesis."""
    # Both the exact Qt tag and the message can contain parentheses.
    for case in sorted(planned, key=len, reverse=True):
        name, _, tag = case.partition('[')
        end = f'{tag[:-1]})'
        if name == function and (tail == end or tail.startswith(f'{end} ')):
            return case, tail.removeprefix(end).strip()
    tag, _, message = tail.partition(')')
    return f'{function}[{tag}]' if tag else function, message.strip()


def record_cut(target: Writer, waiting: list[str], running: str) -> None:
    """Name each case the stopped program did not end. The next one of `running` had started."""
    print('outcomes: the job is about to reach its time limit', flush=True)
    started = next((case for case in waiting if case.partition('[')[0] == running), None)
    for case in waiting:
        if case == started:
            target.start(case)
        else:
            target.write(not_run(case, 'the job reached its time limit'))


def qt_run(binary: str, arguments: list[str]) -> int:
    target = qt_writer(binary, resume=True)
    command = [binary, *arguments]
    if not target:
        return subprocess.run(command, check=False).returncode
    planned = read(target.path).get('qt', {}).get('qt_list', [])
    waiting = dict.fromkeys(planned)
    with (
        target.file,
        subprocess.Popen(
            [*command, '-v1'],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            encoding='utf-8',
            errors='replace',
        ) as process,
    ):
        target.write({'qt_begin': time.time()})
        cut, running = stop_in_time(process), ''
        began = time.monotonic()
        for output in process.stdout:
            print(output, end='', flush=True)
            line = output.rstrip()
            if match := QT_ENTER.fullmatch(line):
                running = match[1]
                began = time.monotonic()
            elif match := QT_RESULT.fullmatch(line):
                kind, function, tail = match.groups()
                if function.rsplit('::', 1)[1] not in {'initTestCase', 'cleanupTestCase'}:
                    case, message = reported_case(function, tail, planned)
                    status = QT_STATUS.get(kind, 'failed')
                    target.end(case, status, time.monotonic() - began, message or kind)
                    waiting.pop(case, None)
                began = time.monotonic()
        status = process.wait()
        if cut.is_set():
            record_cut(target, list(waiting), running)
        target.write({'qt_end': time.time(), 'qt_status': status})
        return status if status >= 0 else 128 - status


def main(argv: list[str]) -> int:  # noqa: PLR0911 - one return per CLI command
    """The steps that are no test program of their own."""
    if len(argv) >= 2 and argv[0] in {'qt-list', 'qt-run'}:
        return (qt_list if argv[0] == 'qt-list' else qt_run)(argv[1], argv[2:])
    if len(argv) == 2 and argv[0] == 'clock' and argv[1].isdigit() and int(argv[1]) > RESERVE:
        # From the job's first step when it noted the time: GitHub's clock started then, or a
        # little earlier, when the machine took the job.
        start = os.environ.get('EDI_JOB_START', '')
        began = int(start) if start.isdigit() else int(time.time())
        print(f'EDI_JOB_DEADLINE={began + (int(argv[1]) - RESERVE) * 60}')
        return 0
    if len(argv) == 2 and argv[0] == 'left' and argv[1].isdigit():
        # For a step after the uploads: red, and nothing started, when the job has too little time.
        left = seconds_left()
        late = left is not None and left < int(argv[1]) * 60
        if late:
            print(f'not run: it may take {argv[1]} minutes; the job has {max(left, 0) / 60:.0f}')
        return int(late)
    if len(argv) == 3 and argv[0] == 'checks' and argv[1] in {'pr', 'night'}:
        checks = json.loads(CHECKS.read_text(encoding='utf-8'))
        rows = [(f'browser::{c}', True) for c, when in checks.items() if argv[1] in when]
        append_list(argv[2], 'browser', rows)
        return 0
    if len(argv) == 2 and argv[0] == 'demo-parts':
        append_list(argv[1], 'app demo', [(test, True) for test in demo_tests()])
        return 0
    if len(argv) > 3 and argv[0] == 'demo' and argv[2] == '--':
        return run_demo(argv[1], argv[3:])
    if len(argv) > 3 and argv[0] == 'run' and argv[2] == '--':
        return run_check(argv[1], argv[3:])
    if len(argv) == 4 and argv[0] == 'result' and argv[2].isdigit() and argv[3].isdigit():
        target, test = browser_check(argv[1])
        finish_check(target, test, int(argv[2]), float(argv[3]))
        return 1 if stops(test, int(argv[2])) else 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
