# SPDX-License-Identifier: BSD-3-Clause
"""Run the app's Qt Quick Test tier one file at a time, and record every function's outcome.

    python3 tools/ci/qt_tier.py RUNNER [--part K/N]     run this part's files
    python3 tools/ci/qt_tier.py RUNNER --list FILE      list every function for the build job

The parts take the files by their measured seconds in app-durations.json; a file longer than PIECE
runs in pieces, each a share of its functions, in different parts. EDI_APP_GROUP names a
group of tests/test-groups.json when a run takes only that group's files (the candidate on macOS,
and a pull request's app-user-data). Without a group the run takes tests/unit/app and the folders
of MORE.

A process for each file means a crash or a hang costs that file alone. Qt Test's own report gives
the outcome of each data row; a function has the worst outcome of its rows (ADR-0147).
Files that schedule named data rows list and record each selected row separately. A function
that names no row there has all its rows in the system tests, which play them one at a time.
"""

from __future__ import annotations

import argparse
import json
import math
import os
import re
import signal
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'tools/ci'))

import ci_shard  # noqa: E402 - beside this script; it imports this module too
import known_reds  # noqa: E402 - beside this script
import outcomes  # noqa: E402 - beside this script

CASES = ROOT / 'tests/unit/app'
MORE = ('app_cases', 'window_geometry')  # under tests/fixtures
FUNCTION = re.compile(r'^(\w+::\w+)\(\)\s*$', re.MULTILINE)
RESULT = re.compile(r'^(PASS|FAIL!|SKIP|XPASS|BPASS|BFAIL)\s*: \w+::(\w+::\w+)\((.*?)\)(.*)$')
NOTE = re.compile(
    r'^(PASS|FAIL!|SKIP|XFAIL|XPASS|BPASS|BFAIL|QDEBUG|QINFO|QWARN|QCRITICAL|QFATAL|Totals|\*+)'
)
WORST = {'passed': 0, 'skipped': 1, 'failed': 2}
OUTCOME = {'PASS': 'passed', 'BPASS': 'passed', 'SKIP': 'skipped', 'BFAIL': 'skipped'}
# Qt Test's own set-up functions are in no list. They are reported only when they fail.
OWN = ('initTestCase', 'cleanupTestCase')
# Seconds: a file measured longer runs in pieces, so no part spends most of its time on one file.
PIECE = 360


def parse(report: str, selected: str = '') -> tuple[dict[str, tuple[str, str]], bool]:
    """Read outcomes, retaining the exact tag for a separately scheduled data row."""
    found: dict[str, tuple[str, str]] = {}
    suite, _, selector = selected.partition('::')
    selected_name, _, selected_tag = selector.partition(':')
    selected_function = f'{suite}::{selected_name}'
    current = None
    for line in report.splitlines():
        if match := RESULT.match(line):
            kind, function, row, rest = match.groups()
            if function == selected_function:
                if row != selected_tag:
                    current = None
                    continue
                function = selected
            outcome = OUTCOME.get(kind, 'failed')
            before, text = found.get(function, ('passed', ''))
            if outcome == before == 'failed':
                text += f'{known_reds.ADDITIONAL_QML_FAILURE}\n'
            if outcome != 'passed':
                text += f'({row}){rest}\n'
            found[function] = (max(before, outcome, key=WORST.get), text)
            current = function if outcome != 'passed' else None
        elif NOTE.match(line):
            current = None
        elif current:  # the values and the place, under a failed line
            outcome, text = found[current]
            found[current] = outcome, f'{text}{line}\n'
    return found, '\nTotals: ' in report


def failure_status(report: str) -> int:
    """The exit status Qt gives these failures: how many there are, at most 127."""
    totals = re.findall(r'^Totals: \d+ passed, (\d+) failed', report, re.MULTILINE)
    return min(sum(map(int, totals)), 127)


def without_cut(
    report: str, done: dict[str, tuple[str, str]], selected: str
) -> dict[str, tuple[str, str]]:
    """The outcomes of a report without its closing line, whose last function may be cut.

    Its failure stays and says so. A pass stays when nothing of the function can follow it: the
    data row was selected alone, or the function has no data rows, so its line names none.
    """
    last = next(filter(None, map(RESULT.match, reversed(report.splitlines()))), None)
    if last is None or not done:
        return done
    function = selected or last[2]
    outcome, message = done.get(function, ('', ''))
    if outcome == 'failed':
        return done | {function: (outcome, f'{message}{known_reds.CUT_QML_FAILURE}\n')}
    if not selected and last[3]:
        return {one: result for one, result in done.items() if one != function}
    return done


def still_running(
    done: dict[str, tuple[str, str]], function: str, why: str
) -> dict[str, tuple[str, str]]:
    """The failure of a function stopped at its own limit, after any failure it already had."""
    outcome, message = done.get(function, ('', ''))
    if outcome == 'failed':
        why = f'{message}{why}{known_reds.CUT_QML_FAILURE}\n'
    return {function: ('failed', why)}


class NotLoadedError(Exception):
    """A file that lists no function, with what the runner said about it."""


def functions(runner: str, case: Path) -> list[str]:
    """What the runner itself says it would run from this file."""
    try:
        done = subprocess.run(
            [runner, '-input', str(case), '-functions'],
            capture_output=True,
            text=True,
            encoding='utf-8',
            errors='replace',
            timeout=120,
            check=False,
            env=os.environ | screens(case),
        )
    except subprocess.TimeoutExpired as error:
        raise NotLoadedError(f'{case.name} lists no function in 120 s') from error
    said = done.stdout + '\n' + done.stderr
    found = FUNCTION.findall(said)
    if done.returncode or not found:
        why = ''.join(text for _, text in parse(said)[0].values())
        raise NotLoadedError(f'{case.name} lists no function (exit {done.returncode})\n{why}')
    return list(dict.fromkeys(found))


def unloaded(case: Path) -> str:
    """The one test that stands for a file that does not load, as Qt Test names it."""
    return f'{case.stem}::compile'


# The checks whose rows the system tests play, one by one or in the walk of a whole lesson
# (tests/system/py/test_tutorial_navigation.py). Only these may have an empty list of rows here.
SYSTEM_TIER_CHECKS = {
    'tst_tutorial_navigation.qml': {
        'test_field_has_an_explicit_group_and_tab_predecessor',
        'test_field_pointer_aims_at_the_input_center',
        'test_status_strip_stays_fixed_and_drives_the_same_tutorial',
    }
}


def data_rows(case: Path) -> dict[str, list[str]]:
    roster = ci_shard.table().get('qt_data_rows', {}).get(case.name)
    return {} if roster is None else json.loads((ROOT / roster).read_text(encoding='utf-8'))


def selectors(runner: str, case: Path) -> list[str]:
    listed = functions(runner, case)
    rows = data_rows(case)
    missing = rows.keys() - {name.partition('::')[2] for name in listed}
    if missing:
        raise NotLoadedError(
            f'{case.name} lists no function for the data rows: {", ".join(sorted(missing))}'
        )
    emptied = {function for function, tags in rows.items() if not tags}
    emptied -= SYSTEM_TIER_CHECKS.get(case.name, set())
    if emptied:
        raise NotLoadedError(
            f'{case.name} plays no row of {", ".join(sorted(emptied))}, and no other test does: '
            'its list of data rows is empty'
        )
    expanded = []
    for function in listed:
        tags = rows.get(function.partition('::')[2])
        if tags is None:
            expanded.append(function)
        else:
            expanded.extend(f'{function}:{tag}' for tag in tags)
    return expanded


def listing(runner: str, files: list[Path]) -> list[tuple[str, bool]]:
    """Every function of these files; a file that does not load is one test, red in its part."""

    def one(case: Path) -> tuple[list[str], bool]:
        try:
            return selectors(runner, case), True
        except NotLoadedError as error:
            print(f'qt-tier: {error}'.rstrip(), flush=True)
            return [unloaded(case)], False

    with ThreadPoolExecutor(4) as pool:
        found = list(pool.map(one, files))
    if not any(loaded for _, loaded in found):
        raise SystemExit('qt-tier: the runner lists no function of any file')
    return [
        (name(case, function), True)
        for case, (listed, _) in zip(files, found, strict=True)
        for function in listed
    ]


def group_paths() -> set[str] | None:
    """The files of the group this run is limited to, None when it takes every app test."""
    wanted = os.environ.get('EDI_APP_GROUP')
    if not wanted:
        return None
    groups = json.loads((ROOT / 'tests/test-groups.json').read_text(encoding='utf-8'))['groups']
    paths = set(groups.get(wanted, {}).get('paths', ()))
    missing = sorted(path for path in paths if not (ROOT / path).is_file())
    if not paths or missing:
        raise SystemExit(f'qt-tier: the {wanted} group names no files, or missing ones: {missing}')
    return paths


def driven() -> set[str]:
    """The files that a Python test runs with inputs it prepares; alone they could only skip."""
    groups = json.loads((ROOT / 'tests/test-groups.json').read_text(encoding='utf-8'))['groups']
    return set(groups['driven-by-a-test']['drivers'])


def cases() -> list[Path]:
    """The Qt Quick files of this run."""
    found = [CASES, *(ROOT / 'tests/fixtures' / folder for folder in MORE)]
    group, elsewhere = group_paths(), driven()
    return sorted(
        case
        for folder in found
        for case in folder.glob('tst_*.qml')
        if case.relative_to(ROOT).as_posix() not in elsewhere
        and (group is None or case.relative_to(ROOT).as_posix() in group)
    )


def screens(case: Path) -> dict[str, str]:
    """The platform of a file that needs screens of its own, described beside it."""
    described = case.with_name('screens.json')
    return {'QT_QPA_PLATFORM': f'offscreen:configfile={described}'} if described.is_file() else {}


# A file, and which of its pieces: piece j of m runs every m-th function from the j-th, or, where
# app-durations.json has each function's seconds (qt_functions), the j-th of m equal shares.
Unit = tuple[Path, int, int]


def limits() -> dict[str, dict]:
    """The files whose functions each run alone, with the seconds one may take (ci-shards.json)."""
    return ci_shard.table().get('qt_function_limits', {})


def measured_functions(platform: str) -> dict[str, dict[str, float]]:
    """The seconds of functions that each run alone, by file; none where they were not timed."""
    table = json.loads((ROOT / 'tools/ci/app-durations.json').read_text(encoding='utf-8'))
    return table.get('qt_functions', {}).get(platform, {})


def function_cost(case: Path, listed: list[str], known: dict[str, float]) -> list[float]:
    """Each function's seconds. One not measured counts with all the time it may take.

    That is its estimate or its long allowance in ci-shards.json, or else the file's limit. A data
    row counts as the average of the measured rows of its function.
    """
    settings = limits().get(case.name, {})
    allowed = settings.get('long_functions', {}) | settings.get('estimates', {})
    rows: dict[str, list[float]] = {}
    for one, seconds in known.items():
        rows.setdefault(one.partition('::')[2].partition(':')[0], []).append(seconds)

    def cost(one: str) -> float:
        function, _, tag = one.partition('::')[2].partition(':')
        if tag and function in rows:
            return mean(rows[function])
        return allowed.get(function, settings.get('limit', mean(known.values())))

    return [known[one] if one in known else cost(one) for one in listed]


def roster(case: Path, known: dict[str, float]) -> list[str]:
    """The functions of a timed file that the tables name, and a blank for each other one."""
    settings, rows = limits().get(case.name, {}), data_rows(case)
    suite = next(iter(known)).partition('::')[0]
    allowed = settings.get('long_functions', {}) | settings.get('estimates', {})
    named = [*known, *(f'{suite}::{function}' for function in allowed)]
    named += [f'{suite}::{function}:{tag}' for function, tags in rows.items() for tag in tags]
    # A function with a list of rows is not run whole.
    whole = {f'{suite}::{function}' for function in rows}
    named = [one for one in dict.fromkeys(named) if one not in whole]
    total = settings.get('functions', 0) + sum(len(tags) - 1 for tags in rows.values())
    return [*named, *[''] * (total - len(named))]


def shares(cost: list[float], count: int) -> list[int]:
    """The share of each function: the longest first, each to the share with the least so far."""
    loads, share = [0.0] * count, [0] * len(cost)
    for index in sorted(range(len(cost)), key=lambda i: (-cost[i], i)):
        share[index] = loads.index(min(loads))
        loads[share[index]] += cost[index]
    return share


def members(unit: Unit, listed: list[str]) -> list[str]:
    """The functions of a file that one of its pieces runs."""
    case, piece, count = unit
    if count == 1:
        return listed
    known = measured_functions(outcomes.platform()).get(case.name)
    if not known:
        return listed[piece::count]
    share = shares(function_cost(case, listed, known), count)
    return [one for one, at in zip(listed, share, strict=True) if at == piece]


def timed_pieces(case: Path, known: dict[str, float], least: int) -> list[tuple[Unit, float]]:
    """The pieces of a file whose functions were timed, and the seconds of each."""
    cost = function_cost(case, roster(case, known), known)
    count = max(least, math.ceil(sum(cost) / PIECE))
    took = [0.0] * count
    for seconds, piece in zip(cost, shares(cost, count), strict=True):
        took[piece] += seconds
    return [((case, piece, count), seconds) for piece, seconds in enumerate(took)]


def pieces(
    found: list[Path],
    seconds: dict[str, float],
    functions: dict[str, dict[str, float]] | None = None,
) -> list[tuple[Unit, float]]:
    """Each file's pieces and the seconds of each; a new file counts as the average."""
    average = mean(seconds.values()) if seconds else 1.0
    limited = limits()
    minimum_pieces = ci_shard.table().get('qt_file_pieces', {})
    units = []
    for case in found:
        took = seconds.get(case.name, average)
        settings = limited.get(case.name, {})
        if known := (functions or {}).get(case.name):
            units += timed_pieces(case, known, minimum_pieces.get(case.name, 1))
            continue
        if settings:
            extra = sum(len(tags) - 1 for tags in data_rows(case).values())
            took = settings['limit'] * (settings['functions'] + extra)
            took += sum(
                seconds - settings['limit']
                for seconds in settings.get('long_functions', {}).values()
            )
        count = max(minimum_pieces.get(case.name, 1), math.ceil(took / PIECE))
        units += [((case, piece, count), took / count) for piece in range(count)]
    return units


def split(
    found: list[Path],
    seconds: dict[str, float],
    count: int,
    start: list[float] | None = None,
    functions: dict[str, dict[str, float]] | None = None,
) -> list[list[Unit]]:
    """Longest piece first, each to the part with the least, which starts at its `start`."""
    parts: list[list[Unit]] = [[] for _ in range(count)]
    units = sorted(pieces(found, seconds, functions), key=lambda u: (-u[1], u[0][0].name, u[0][1]))
    forced_pieces = ci_shard.table().get('qt_file_pieces', {})
    placements = ci_shard.app_parts(
        [took for _, took in units],
        start or [0.0] * count,
        spread=[case.name if case.name in forced_pieces else None for (case, _, _), _ in units],
    )
    for index, (unit, _) in zip(placements, units, strict=True):
        parts[index].append(unit)
    return parts


def measured(platform: str) -> dict[str, float]:
    """The seconds of each Qt Quick file, Linux's where the platform has none."""
    table = json.loads((ROOT / 'tools/ci/app-durations.json').read_text(encoding='utf-8'))
    tier = table.get('qt_quick', {})
    return tier.get(platform, tier.get('Linux', {}))


def loads(platform: str, count: int, start: list[float] | None = None) -> list[float]:
    """The seconds of Qt Quick files in each part."""
    seconds = measured(platform)
    functions = measured_functions(platform)
    took = dict(pieces(cases(), seconds, functions))
    parts = split(cases(), seconds, count, start, functions)
    return [sum(took[unit] for unit in part) for part in parts]


def before(platform: str, count: int) -> list[float] | None:
    """What each part runs before its Qt Quick files, as the shard plan placed them."""
    cadence = os.environ.get('CI_CADENCE', '')
    return ci_shard.unit_loads(platform, cadence, count)


def name(case: Path, function: str) -> str:
    return f'{case.relative_to(ROOT).as_posix()}::{function}'


def shown(unit: Unit) -> str:
    case, piece, count = unit
    return case.name if count == 1 else f'{case.name} ({piece + 1}/{count})'


def native_command(command: list[str], case: Path) -> tuple[list[str], bool]:
    if sys.platform.startswith('linux') and case.name in ci_shard.table().get(
        'qt_opengl_files', ()
    ):
        launcher = ROOT / 'tests/fixtures/scan_views/run.sh'
        return ['bash', str(launcher), *command], True
    return command, False


def stop_case(process: subprocess.Popen, *, isolated: bool) -> None:
    if not isolated:
        process.kill()
        return
    try:
        os.killpg(process.pid, signal.SIGTERM)
        process.wait(timeout=1)
    except ProcessLookupError:
        pass
    except subprocess.TimeoutExpired:
        os.killpg(process.pid, signal.SIGKILL)


def run_case(
    command: list[str],
    case: Path,
    timeout: float | None,
    environment: dict[str, str] | None = None,
) -> int:
    command, isolated = native_command(command, case)
    if not isolated:
        return subprocess.run(command, check=False, env=environment, timeout=timeout).returncode
    # An OpenGL file owns a private display server as well as a Qt process.
    with subprocess.Popen(command, env=environment, start_new_session=True) as process:
        try:
            return process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            stop_case(process, isolated=isolated)
            raise


def completed_rows(log: Path, offset: int, function: str) -> tuple[int, set[str]]:
    """Read new, complete Qt Test results for this function only."""
    rows: set[str] = set()
    if not log.is_file():
        return offset, rows
    with log.open(encoding='utf-8', errors='replace') as report:
        report.seek(offset)
        for line in iter(report.readline, ''):
            if not line.endswith('\n'):
                break
            offset = report.tell()
            if (match := RESULT.match(line)) and match[2] == function and match[3]:
                rows.add(match[3])
    return offset, rows


def execute_with_row_progress(
    command: list[str],
    log: Path,
    function: str,
    limit: float,
    left: float | None,
    environment: dict[str, str] | None = None,
    *,
    case: Path | None = None,
) -> tuple[int | None, bool]:
    """Allow a new row its own interval without extending the job deadline."""
    command, isolated = native_command(command, case) if case is not None else (command, False)
    began = time.monotonic()
    inactive = began + limit
    job_deadline = math.inf if left is None else began + left
    seen: set[str] = set()
    offset = 0
    with subprocess.Popen(command, env=environment, start_new_session=isolated) as process:
        while process.poll() is None:
            offset, rows = completed_rows(log, offset, function)
            if rows - seen:
                seen.update(rows)
                inactive = time.monotonic() + limit
            deadline = min(inactive, job_deadline)
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                stop_case(process, isolated=isolated)
                return None, job_deadline <= inactive
            try:
                return process.wait(timeout=min(remaining, 0.1)), False
            except subprocess.TimeoutExpired:
                continue
        return process.returncode, False


def native_environment(case: Path, folder: Path) -> dict[str, str]:
    environment = os.environ | screens(case) | {outcomes.STACKS: str(folder)}
    if case.name == 'tst_post_release_stability.qml':
        if not environment.get('EDI_ACCEPTANCE_REFERENCE'):
            from tests.fixtures.post_release_stability.inputs import (  # noqa: PLC0415 - only the stability case needs these fixtures
                generate,
            )

            environment['EDI_ACCEPTANCE_REFERENCE'] = str(generate(folder / 'stability'))
        source = (ROOT / 'tests/fixtures/online_sources/easydiffraction').as_uri()
        environment.setdefault('EDI_ONLINE_SOURCES', f'cod={source};easydiffraction={source}')
    if case.name == 'tst_e04_t1_projects.qml' and not environment.get('EDI_ONLINE_SOURCES'):
        # Without this the app fetches the examples of the last release. The case expects the
        # values of the fixed copies.
        from tests.fixtures.e04_t1.project_actor import (  # noqa: PLC0415 - only this case opens the examples
            PROJECT_CASES,
            project_collection,
        )

        collection = folder / 'collection'
        collection.mkdir()
        source = project_collection(collection, PROJECT_CASES).as_uri()
        environment['EDI_ONLINE_SOURCES'] = f'cod={source};easydiffraction={source}'
    return environment


def data_row(batch: list[str]) -> str:
    """The one data row these functions name, or nothing."""
    return batch[0] if len(batch) == 1 and ':' in batch[0].partition('::')[2] else ''


def execute(
    runner: str, case: Path, batch: list[str], limit: float | None
) -> tuple[dict, bool, bool]:
    """Run the file, or these functions of it, and read each function's outcome.

    Also says whether the job's time ran out, and whether the runner exited with a status its
    failures do not explain (a crash, perhaps after its last function). In a file with a function
    limit, the batch's one function fails when it reaches the limit. A run without Qt's closing
    totals has a failed row of its own, `totals`.
    """
    left = outcomes.seconds_left()
    stop = min((x for x in (left, limit) if x is not None), default=None)
    began = time.monotonic()
    aggregate = (
        len(batch) == 1 and ':' not in batch[0].partition('::')[2] and case.name in limits()
    )
    out_of_time = False
    with tempfile.TemporaryDirectory() as folder:
        log = Path(folder) / 'report.txt'
        command = [runner, '-input', str(case), '-o', f'{log},txt', '-o', '-,txt', *batch]
        if limit is not None and aggregate:
            status, out_of_time = execute_with_row_progress(
                command,
                log,
                batch[0],
                limit,
                left,
                native_environment(case, Path(folder)),
                case=case,
            )
        else:
            try:
                status = run_case(
                    command,
                    case,
                    None if stop is None else max(stop, 1),
                    native_environment(case, Path(folder)),
                )
            except subprocess.TimeoutExpired:
                status = None
                out_of_time = stop == left
        text = log.read_text(encoding='utf-8', errors='replace') if log.exists() else ''
        stacks = outcomes.crash_stacks(folder)
    done, ended = parse(text, data_row(batch))
    if not ended:
        done = without_cut(text, done, data_row(batch))
    if status is None and not out_of_time:
        why = 'without a completed data row' if aggregate else 'for this file'
        done = still_running(done, batch[0], f'still running after the {limit:g} s limit {why}\n')
    each = time.monotonic() - began
    crashed = status not in {0, None} and (not ended or status != failure_status(text))
    if status != 0:
        why = 'reached the time limit' if status is None else f'exited {status}'
        why += ', which its failed cases do not explain' if crashed else ''
        print(f'qt-tier: {case.name} {" ".join(batch)} {why}'.rstrip(), flush=True)
    if not ended:  # what the program does after its last function may not have run
        why = f"the program ended without Qt's closing totals: {' '.join(batch) or 'whole file'}\n"
        why += f'{stacks}\n' if stacks else ''
        done |= {f'{case.stem}::totals': ('failed', why)}
    # The recorded functions share the program's whole time, so the times of a file add up to it.
    each /= max(sum(recorded(function, result[0]) for function, result in done.items()), 1)
    return {function: (*result, each) for function, result in done.items()}, out_of_time, crashed


def recorded(function: str, outcome: str) -> bool:
    """Whether an outcome is written: Qt's own set-up and end only when they failed."""
    return function.rpartition('::')[2] not in OWN or outcome == 'failed'


def record(target: outcomes.Writer, case: Path, done: dict[str, tuple[str, str, float]]) -> None:
    """Write each function's outcome; the file's own set-up and end only when they failed."""
    for function, (outcome, message, each) in done.items():
        if not recorded(function, outcome):
            continue
        where = known_reds.qml_identity(message) if outcome == 'failed' else None
        phase = 'call' if where else ''
        target.end(name(case, function), outcome, each, message, phase=phase, error=where or '')


def note_running(
    target: outcomes.Writer | None, case: Path, batch: list[str], found: dict
) -> None:
    """Record the function a cut run was in, the first without a result, as started."""
    if target and (waiting := [function for function in batch if function not in found]):
        target.start(name(case, waiting[0]))


def all_listed(case: Path, found: dict[str, tuple[str, str, float]], known: dict) -> bool:
    """Whether every failure is a known red that failed where its entry says it does."""
    return all(
        (entry := known.get(name(case, function)))
        and entry.matches('call', known_reds.qml_identity(message), message)
        for function, (outcome, message, _) in found.items()
        if outcome == 'failed'
    )


def invocation_limit(case: Path, *, separately: bool, selector: str = '') -> float | None:
    """Apply the measured function allowance outside each independently scheduled process."""
    settings = limits().get(case.name, {})
    function = selector.partition('::')[2].partition(':')[0]
    limit = settings.get('long_functions', {}).get(function, settings.get('limit'))
    if limit is None and separately:
        configured = os.environ.get('QTEST_FUNCTION_TIMEOUT', '').strip()
        if configured.isdecimal() and (milliseconds := int(configured)) > 0:
            return milliseconds / 1000
    return limit


def run(
    runner: str,
    unit: Unit,
    target: outcomes.Writer | None,
    known: dict,
    plan: tuple[list[str], str] | None = None,
) -> tuple[int, bool]:
    """Run one file or piece as planned; how many functions ended, and whether all are well.

    A function listed as a known red on this platform may fail where its entry says it does. In a
    file with a function limit each function runs alone, so a hang costs that function alone.
    """
    case = unit[0]
    plan = plan or planned(runner, unit)
    expected = plan[0]
    if plan[1]:
        print(f'qt-tier: {plan[1]}', flush=True)
        if target and expected:
            record(target, case, {expected[0]: ('failed', plan[1], 0.0)})
        return len(expected), False
    # A piece names its functions; individually scheduled selectors keep their own deadline.
    separately = bool(data_rows(case)) or case.name in ci_shard.table().get('qt_file_pieces', {})
    batches = (
        [[function] for function in expected]
        if separately or invocation_limit(case, separately=separately) is not None
        else [expected if unit[2] > 1 else []]
    )
    found: dict[str, tuple[str, str, float]] = {}
    well = True
    while batches:
        batch = batches.pop(0)
        allowance = invocation_limit(
            case, separately=separately, selector=batch[0] if len(batch) == 1 else ''
        )
        done, out_of_time, crashed = execute(runner, case, batch, allowance)
        well = well and not crashed
        if target:
            record(target, case, done)
        found |= done
        if out_of_time:
            note_running(target, case, batch or expected, found)
            break
        # A crash ends the program. The function it came in is the last one begun or the next, so
        # the first without a result runs alone, and the others go on after it.
        left_over = [function for function in batch or expected if function not in found]
        if left_over and len(batch or expected) == 1:
            ended = {left_over[0]: ('failed', 'the program ended in this function', 0.0)}
            found |= ended
            if target:
                record(target, case, ended)
        elif left_over:
            batches += [left_over[:1], left_over[1:]] if left_over[1:] else [left_over]
    missing = [function for function in expected if function not in found]
    if missing:
        print(f'qt-tier: {shown(unit)} no result: {", ".join(missing)}', flush=True)
    return len(found), well and not missing and all_listed(case, found, known)


def planned(runner: str, unit: Unit) -> tuple[list[str], str]:
    """The functions a part is going to run from a file, or why it cannot run the file."""
    try:
        listed = members(unit, selectors(runner, unit[0]))
    except NotLoadedError as error:
        return [unloaded(unit[0])], str(error).rstrip()
    # The runner takes no names for the whole file, so an empty piece must not reach it.
    return listed, '' if listed else f'{shown(unit)} has no function; see ci-shards.json'


def part_units(files: list[Path], platform: str, part: str) -> list[Unit]:
    """What a part runs, named as K/N."""
    k, n = (int(number) for number in part.split('/'))
    if not 1 <= k <= n:
        raise SystemExit(f'qt-tier: no part {part}')
    functions = measured_functions(platform)
    return split(files, measured(platform), n, before(platform, n), functions)[k - 1]


def timed_run(runner: str, unit: Unit, target, known: dict, plan) -> tuple[int, bool]:
    """run(), with a line that says how the file ended."""
    began = time.monotonic()
    count, good = run(runner, unit, target, known, plan)
    took = f'{count} functions, {time.monotonic() - began:.0f} s'
    print(f'qt-tier: {"passed" if good else "FAILED"} {shown(unit)}, {took}', flush=True)
    return count, good


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('runner', nargs='?')
    parser.add_argument('--part', default='1/1')
    parser.add_argument('--list', dest='target')
    parser.add_argument(
        '--python-files', action='store_true', help="print the group's pytest files"
    )
    args = parser.parse_args()
    if args.python_files:
        # The group's other Python files run with the core tests (tools/ci/core-tests.sh).
        found = sorted(
            path for path in group_paths() or () if path.endswith('.py') and '/app/' in path
        )
        if not found:
            raise SystemExit('qt-tier: the app group names no pytest file')
        print('\n'.join(found))
        return 0
    if not args.runner:
        parser.error('name the test runner')
    files = cases()
    if not files:
        raise SystemExit('qt-tier: no tst_*.qml file')
    if args.target:
        rows = listing(args.runner, files)
        outcomes.append_list(args.target, 'qt', rows)
        print(f'outcomes: listed {len(rows)} tests of qt')
        return 0
    target = outcomes.writer(f'qt {args.part}')
    ran, failed = 0, []
    platform = outcomes.platform()
    known = {test: red for test, red in known_reds.read().items() if platform in red.platforms}
    mine = part_units(files, platform, args.part)
    with ThreadPoolExecutor(4) as pool:
        plans = list(pool.map(lambda unit: planned(args.runner, unit), mine))
    if target:
        target.plan([
            name(unit[0], function)
            for unit, (listed, _) in zip(mine, plans, strict=True)
            for function in listed
        ])
    for unit, plan in zip(mine, plans, strict=True):
        left = outcomes.seconds_left()
        if left is not None and left <= 0:
            print(f'qt-tier: stopped before {shown(unit)} at the job time limit', flush=True)
            failed.append(shown(unit))
            break
        count, good = timed_run(args.runner, unit, target, known, plan)
        ran += count
        if not good:
            failed.append(shown(unit))
    if target and target.rest() and not failed:
        failed.append('tests not run')
    print(f'qt-tier: {ran} functions, {len(failed)} files not well: {", ".join(failed) or "none"}')
    return 1 if failed or not ran else 0


if __name__ == '__main__':
    sys.exit(main())
