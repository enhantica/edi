# SPDX-License-Identifier: BSD-3-Clause
"""Run the app's Qt Quick Test tier one file at a time, and record every function's outcome.

    python3 tools/ci/qt_tier.py RUNNER [--part K/N]     run this part's files
    python3 tools/ci/qt_tier.py RUNNER --list FILE      list every function for the build job

A process for each file means a crash or a hang costs that file alone. Qt Test's own report gives
the outcome of each data row; a function has the worst outcome of its rows (ADR-0145).
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/ci'))

import outcomes  # noqa: E402 - beside this script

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


def parse(report: str) -> tuple[dict[str, tuple[str, str]], bool]:
    """Each function's outcome and messages, and whether the runner reached the end."""
    found: dict[str, tuple[str, str]] = {}
    current = None
    for line in report.splitlines():
        if match := RESULT.match(line):
            kind, function, row, rest = match.groups()
            outcome = OUTCOME.get(kind, 'failed')
            before, text = found.get(function, ('passed', ''))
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


def functions(runner: str, case: Path) -> list[str]:
    """What the runner itself says it would run from this file."""
    done = subprocess.run(
        [runner, '-input', str(case), '-functions'],
        capture_output=True,
        text=True,
        encoding='utf-8',
        errors='replace',
        timeout=120,
        check=False,
    )
    found = FUNCTION.findall(done.stdout + '\n' + done.stderr)
    if done.returncode or not found:
        raise SystemExit(f'qt-tier: {case.name} lists no function (exit {done.returncode})')
    return list(dict.fromkeys(found))


def name(case: Path, function: str) -> str:
    return f'{case.relative_to(ROOT).as_posix()}::{function}'


def run(runner: str, case: Path, target: outcomes.Writer | None) -> tuple[int, bool]:
    """Run one file; how many functions ended, and whether all of them are well."""
    expected = functions(runner, case)
    if target:
        for function in expected:
            target.start(name(case, function))
    began, left = time.monotonic(), outcomes.seconds_left()
    with tempfile.TemporaryDirectory() as folder:
        log = Path(folder) / 'report.txt'
        command = [runner, '-input', str(case), '-o', f'{log},txt', '-o', '-,txt']
        try:
            status = subprocess.run(
                command, check=False, timeout=None if left is None else max(left, 1)
            ).returncode
        except subprocess.TimeoutExpired:
            status = None
        text = log.read_text(encoding='utf-8', errors='replace') if log.exists() else ''
    found, ended = parse(text)
    # Without the closing line the last function may have had more data rows.
    if not ended and found:
        found.pop(next(reversed(found)))
    each = (time.monotonic() - began) / max(len(found), 1)
    for function, (outcome, message) in found.items():
        own = function.rpartition('::')[2] in OWN
        if target and (not own or outcome == 'failed'):
            target.end(name(case, function), outcome, each, message)
    missing = [function for function in expected if function not in found]
    if status != 0 or missing:
        why = 'reached the time limit' if status is None else f'exited {status}'
        print(f'qt-tier: {case.name} {why}; no result: {", ".join(missing) or "none"}', flush=True)
    return len(found), status == 0 and not missing


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('runner')
    parser.add_argument('--part', default='1/1')
    parser.add_argument('--list', dest='target')
    args = parser.parse_args()
    cases = sorted(CASES.glob('tst_*.qml'))
    if not cases:
        raise SystemExit('qt-tier: no tst_*.qml file')
    if args.target:
        with ThreadPoolExecutor(4) as pool:
            found = pool.map(lambda case: functions(args.runner, case), cases)
            rows = [
                (name(c, f), True) for c, listed in zip(cases, found, strict=True) for f in listed
            ]
        outcomes.append_list(args.target, 'qt', rows)
        print(f'outcomes: listed {len(rows)} tests of qt')
        return 0
    k, n = (int(number) for number in args.part.split('/'))
    if not 1 <= k <= n:
        raise SystemExit(f'qt-tier: no part {args.part}')
    target = outcomes.writer(f'qt {args.part}')
    ran, failed = 0, []
    for case in cases[k - 1 :: n]:
        left = outcomes.seconds_left()
        if left is not None and left <= 0:
            print(f'qt-tier: stopped before {case.name} at the job time limit', flush=True)
            failed.append(case.name)
            break
        count, good = run(args.runner, case, target)
        ran += count
        if not good:
            failed.append(case.name)
    print(f'qt-tier: {ran} functions, {len(failed)} files not well: {", ".join(failed) or "none"}')
    return 1 if failed or not ran else 0


if __name__ == '__main__':
    sys.exit(main())
