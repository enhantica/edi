# SPDX-License-Identifier: BSD-3-Clause
"""Run the app's Qt Quick Test tier one file at a time, and record every function's outcome.

    python3 tools/ci/qt_tier.py RUNNER [--part K/N]     run this part's files
    python3 tools/ci/qt_tier.py RUNNER --list FILE      list every function for the build job

The parts take the files by their measured seconds in app-durations.json; a file longer than PIECE
runs in pieces, each a share of its functions, in different parts. EDI_APP_GROUP names a
group of tests/test-groups.json when a run takes only that group's files (the candidate on macOS).

A process for each file means a crash or a hang costs that file alone. Qt Test's own report gives
the outcome of each data row; a function has the worst outcome of its rows (ADR-0147).
Files that schedule named data rows list and record each selected row separately.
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
sys.path.insert(0, str(ROOT / 'tools/ci'))
sys.path.insert(1, str(ROOT))

import ci_shard  # noqa: E402 - beside this script; it imports this module too
import known_reds  # noqa: E402 - beside this script
import outcomes  # noqa: E402 - beside this script

from tests.fixtures.online_sources.build_boundary_collection import (
    build as build_catalogue,  # noqa: E402
)

CASES = ROOT / 'tests/unit/app'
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
    expanded = []
    for function in listed:
        tags = rows.get(function.partition('::')[2])
        if tags:
            expanded.extend(f'{function}:{tag}' for tag in tags)
        else:
            expanded.append(function)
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


def cases() -> list[Path]:
    """The Qt Quick files of this run."""
    group = group_paths()
    found = sorted(CASES.glob('tst_*.qml'))
    return [case for case in found if group is None or case.relative_to(ROOT).as_posix() in group]


# A file, and which of its pieces: piece j of m runs every m-th function from the j-th.
Unit = tuple[Path, int, int]


def limits() -> dict[str, dict]:
    """The files whose functions each run alone, with the seconds one may take (ci-shards.json)."""
    return ci_shard.table().get('qt_function_limits', {})


def pieces(found: list[Path], seconds: dict[str, float]) -> list[tuple[Unit, float]]:
    """Each file's pieces and the seconds of each; a new file counts as the average."""
    average = mean(seconds.values()) if seconds else 1.0
    limited = limits()
    minimum_pieces = ci_shard.table().get('qt_file_pieces', {})
    units = []
    for case in found:
        took = seconds.get(case.name, average)
        settings = limited.get(case.name, {})
        if settings:
            extra = sum(len(tags) - 1 for tags in data_rows(case).values())
            took = settings['limit'] * (settings['functions'] + extra)
        count = max(minimum_pieces.get(case.name, 1), math.ceil(took / PIECE))
        units += [((case, piece, count), took / count) for piece in range(count)]
    return units


def split(
    found: list[Path], seconds: dict[str, float], count: int, start: list[float] | None = None
) -> list[list[Unit]]:
    """Longest piece first, each to the part with the least, which starts at its `start`."""
    parts: list[list[Unit]] = [[] for _ in range(count)]
    units = sorted(pieces(found, seconds), key=lambda u: (-u[1], u[0][0].name, u[0][1]))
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
    took = dict(pieces(cases(), seconds))
    return [sum(took[unit] for unit in part) for part in split(cases(), seconds, count, start)]


def before(platform: str, count: int) -> list[float] | None:
    """What each part runs before its Qt Quick files, as the shard plan placed them."""
    cadence = os.environ.get('CI_CADENCE', '')
    return ci_shard.unit_loads(platform, cadence, count)


def name(case: Path, function: str) -> str:
    return f'{case.relative_to(ROOT).as_posix()}::{function}'


def shown(unit: Unit) -> str:
    case, piece, count = unit
    return case.name if count == 1 else f'{case.name} ({piece + 1}/{count})'


def invocation(case: Path, folder: Path, command: list[str]) -> tuple[list[str], dict, bool]:
    """Prepare independently authored inputs for files that need them."""
    environment = os.environ.copy()
    if not environment.get('EDI_ACCEPTANCE_REFERENCE'):
        if case.name == 'tst_magnetic_structure_type.qml':
            from tests.fixtures.magnetic_type.inputs import native_inputs

            environment['EDI_ACCEPTANCE_REFERENCE'] = str(native_inputs(folder / 'magnetic'))
        elif case.name == 'tst_replaced_data_drawn.qml':
            from tests.fixtures.untitled_work.inputs import generate

            environment['EDI_ACCEPTANCE_REFERENCE'] = str(generate(folder / 'replacement'))
        elif case.name == 'tst_post_release_stability.qml':
            from tests.fixtures.post_release_stability.inputs import generate

            environment['EDI_ACCEPTANCE_REFERENCE'] = str(generate(folder / 'stability'))
    if case.name in {'tst_e04_t4.qml', 'tst_post_release_stability.qml'}:
        catalogue = ROOT / 'tests/fixtures/online_sources/easydiffraction'
        if case.name == 'tst_e04_t4.qml':
            catalogue = build_catalogue(folder / 'catalogue', include_catalogue=True)
        source = catalogue.as_uri()
        environment.setdefault('EDI_ONLINE_SOURCES', f'cod={source};easydiffraction={source}')
    linux_capture_ready = environment.get('APP_DISPLAY') and environment.get('QT_QPA_PLATFORM') == 'xcb'
    capture = case.name == 'tst_replaced_data_drawn.qml' and (
        sys.platform == 'darwin' or (sys.platform == 'linux' and not linux_capture_ready)
    )
    if capture:
        environment.pop('QT_QPA_PLATFORM', None)
        environment.pop('QT_QUICK_BACKEND', None)
        environment['EDI_CAPTURE_HEIGHT'] = '960'
        environment['RUNNER_TEMP'] = str(folder)
        command = ['bash', str(ROOT / 'tests/fixtures/scan_views/run.sh'), *command]
    return command, environment, capture


def run_invocation(command: list[str], environment: dict, capture: bool, stop: float | None) -> int:
    if not capture:
        return subprocess.run(command, env=environment, check=False, timeout=stop).returncode
    # The Xwayland and Weston children must stop with the Qt process on a deadline.
    with subprocess.Popen(command, env=environment, start_new_session=True) as process:
        try:
            return process.wait(timeout=stop)
        except (subprocess.TimeoutExpired, KeyboardInterrupt):
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            process.wait()
            raise


def direct(runner: str, arguments: list[str]) -> int:
    """Keep the chosen Qt arguments while giving a selected native file its own environment."""
    command = [runner, *arguments]
    if '-input' not in arguments or arguments.index('-input') + 1 == len(arguments):
        return subprocess.run(command, check=False).returncode
    case = Path(arguments[arguments.index('-input') + 1])
    with tempfile.TemporaryDirectory() as folder:
        command, environment, capture = invocation(case, Path(folder), command)
        return run_invocation(command, environment, capture, None)


def execute(
    runner: str, case: Path, batch: list[str], limit: float | None
) -> tuple[dict, bool, bool]:
    """Run the file, or these functions of it, and read each function's outcome.

    Also says whether the job's time ran out, and whether the runner exited badly with no failure
    to show for it (a crash). In a file with a function limit, the batch's one function fails when
    it reaches the limit.
    """
    left = outcomes.seconds_left()
    stop = min((x for x in (left, limit) if x is not None), default=None)
    began = time.monotonic()
    with tempfile.TemporaryDirectory() as folder:
        log = Path(folder) / 'report.txt'
        command = [runner, '-input', str(case), '-o', f'{log},txt', '-o', '-,txt', *batch]
        try:
            command, environment, capture = invocation(case, Path(folder), command)
        except (ImportError, OSError, ValueError) as error:
            print(f'qt-tier: could not prepare {case.name}: {error}', flush=True)
            return {}, False, True
        try:
            remaining = None if stop is None else max(stop - (time.monotonic() - began), 1)
            status = run_invocation(command, environment, capture, remaining)
        except subprocess.TimeoutExpired:
            status = None
        text = log.read_text(encoding='utf-8', errors='replace') if log.exists() else ''
    selected = batch[0] if len(batch) == 1 and ':' in batch[0].partition('::')[2] else ''
    done, ended = parse(text, selected)
    # Without the closing line the last function may have had more data rows.
    if not ended and done:
        done.pop(next(reversed(done)))
    out_of_time = status is None and stop == left
    if status is None and not out_of_time:
        done = {batch[0]: ('failed', f'still running after the {limit:g} s limit for this file\n')}
    each = (time.monotonic() - began) / max(len(done), 1)
    if status != 0:
        why = 'reached the time limit' if status is None else f'exited {status}'
        print(f'qt-tier: {case.name} {" ".join(batch)} {why}'.rstrip(), flush=True)
    crashed = status not in {0, None} and all(outcome != 'failed' for outcome, _ in done.values())
    return {function: (*result, each) for function, result in done.items()}, out_of_time, crashed


def record(target: outcomes.Writer, case: Path, done: dict[str, tuple[str, str, float]]) -> None:
    """Write each function's outcome; the file's own set-up and end only when they failed."""
    for function, (outcome, message, each) in done.items():
        if function.rpartition('::')[2] in OWN and outcome != 'failed':
            continue
        where = known_reds.qml_identity(message) if outcome == 'failed' else None
        phase = 'call' if where else ''
        target.end(name(case, function), outcome, each, message, phase=phase, error=where or '')


def all_listed(case: Path, found: dict[str, tuple[str, str, float]], known: dict) -> bool:
    """Whether every failure is a known red that failed where its entry says it does."""
    return all(
        (entry := known.get(name(case, function)))
        and entry.matches('call', known_reds.qml_identity(message), message)
        for function, (outcome, message, _) in found.items()
        if outcome == 'failed'
    )


def invocation_limit(case: Path, *, separately: bool) -> float | None:
    """Apply Qt's configured function timeout outside each independently scheduled process."""
    limit = limits().get(case.name, {}).get('limit')
    if limit is None and separately:
        configured = os.environ.get('QTEST_FUNCTION_TIMEOUT', '').strip()
        if configured.isdecimal() and (milliseconds := int(configured)) > 0:
            return milliseconds / 1000
    return limit


def run(runner: str, unit: Unit, target: outcomes.Writer | None, known: dict) -> tuple[int, bool]:
    """Run one file or piece; how many functions ended, and whether all of them are well.

    A function listed as a known red on this platform may fail where its entry says it does. In a
    file with a function limit each function runs alone, so a hang costs that function alone.
    """
    case = unit[0]
    try:
        expected = selectors(runner, case)[unit[1] :: unit[2]]
    except NotLoadedError as error:
        print(f'qt-tier: {error}'.rstrip(), flush=True)
        if target:
            target.start(name(case, unloaded(case)))
            record(target, case, {unloaded(case): ('failed', str(error), 0.0)})
        return 1, False
    # A piece names its functions; individually scheduled selectors keep their own deadline.
    separately = bool(data_rows(case)) or case.name in ci_shard.table().get('qt_file_pieces', {})
    limit = invocation_limit(case, separately=separately)
    batches = (
        [[function] for function in expected]
        if separately or limit is not None
        else [expected if unit[2] > 1 else []]
    )
    if target:
        for function in expected:
            target.start(name(case, function))
    found: dict[str, tuple[str, str, float]] = {}
    well = True
    while batches:
        batch = batches.pop(0)
        done, out_of_time, crashed = execute(runner, case, batch, limit)
        well = well and not crashed and not out_of_time
        if target:
            record(target, case, done)
        for function, (outcome, message, _) in done.items():
            if outcome == 'skipped' and case.name == 'tst_replaced_data_drawn.qml':
                print(f'qt-tier: NOT RUN {name(case, function)} {message.splitlines()[0]}', flush=True)
                well = False
        found |= done
        if out_of_time:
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


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('runner', nargs='?')
    parser.add_argument('--part', default='1/1')
    parser.add_argument('--list', dest='target')
    parser.add_argument('--direct', nargs=argparse.REMAINDER, help="pass the remaining options to one Qt runner")
    parser.add_argument(
        '--python-files', action='store_true', help="print the group's pytest files"
    )
    args = parser.parse_args()
    if args.python_files:
        found = sorted(path for path in group_paths() or () if path.endswith('.py'))
        if not found:
            raise SystemExit('qt-tier: the app group names no pytest file')
        print('\n'.join(found))
        return 0
    if not args.runner:
        parser.error('name the test runner')
    if args.direct is not None:
        return direct(args.runner, args.direct)
    files = cases()
    if not files:
        raise SystemExit('qt-tier: no tst_*.qml file')
    if args.target:
        rows = listing(args.runner, files)
        outcomes.append_list(args.target, 'qt', rows)
        print(f'outcomes: listed {len(rows)} tests of qt')
        return 0
    k, n = (int(number) for number in args.part.split('/'))
    if not 1 <= k <= n:
        raise SystemExit(f'qt-tier: no part {args.part}')
    target = outcomes.writer(f'qt {args.part}')
    ran, failed = 0, []
    platform = outcomes.platform()
    known = ({test: red for test, red in known_reds.read().items() if platform in red.platforms}
             if target is not None else {})
    for unit in split(files, measured(platform), n, before(platform, n))[k - 1]:
        left = outcomes.seconds_left()
        if left is not None and left <= 0:
            print(f'qt-tier: stopped before {shown(unit)} at the job time limit', flush=True)
            failed.append(shown(unit))
            break
        count, good = run(args.runner, unit, target, known)
        ran += count
        if not good:
            failed.append(shown(unit))
    print(f'qt-tier: {ran} functions, {len(failed)} files not well: {", ".join(failed) or "none"}')
    return 1 if failed or not ran else 0


if __name__ == '__main__':
    sys.exit(main())
