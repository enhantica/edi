# SPDX-License-Identifier: BSD-3-Clause
"""Run the native scan/save suites and recognize their exact registered failures."""

import re
import subprocess
import sys
from collections import Counter

import known_reds
import outcomes

SOURCE = 'app/tests/scan_save_tests.cpp'
SUITES = ['ScanSaveTests', 'SetAsideFolderTests']
FAILURE = re.compile(r'^FAIL!\s*: (ScanSaveTests::\w+)\(\) (.*)$')
LOCATION = re.compile(r'\s*Loc: \[(?:.*[/\\])?(app/tests/scan_save_tests\.cpp\(\d+\))\]$')
FINISHED = re.compile(r'^\*+ Finished testing of (\w+) \*+$', re.MULTILINE)
TOTALS = re.compile(r'^Totals: \d+ passed, (\d+) failed,', re.MULTILINE)


def listed_failures(
    report: str, status: int, entries: dict[str, known_reds.KnownRed], platform: str | None
) -> list[tuple[str, known_reds.KnownRed]]:
    """Only a complete pair of suites with one registered assertion per failed case qualifies."""
    if status <= 0 or FINISHED.findall(report) != SUITES:
        return []
    counts = TOTALS.findall(report)
    if counts != [str(status), '0'] or re.search(r'^(?:QFATAL|XPASS)\s*:', report, re.MULTILINE):
        return []

    lines = report.splitlines()
    matched = {}
    for index, line in enumerate(lines[:-1]):
        if not line.startswith('FAIL!'):
            continue
        failure = FAILURE.fullmatch(line)
        location = LOCATION.fullmatch(lines[index + 1])
        if not failure or not location:
            return []
        node = f'{SOURCE}::{failure[1]}'
        entry = entries.get(node)
        error = f'{location[1]} {failure[2].rsplit(" (", 1)[0]}'
        if node in matched or not entry or platform not in entry.platforms:
            return []
        if not entry.matches('call', error, failure[2]):
            return []
        matched[node] = entry
    return list(matched.items()) if len(matched) == status else []


def unproven(report: str, listed: list[str]) -> list[str]:
    """What a run that ended well did not show: a suite, or one result of each listed case."""
    problems = [
        f'{suite} did not finish' for suite in SUITES if suite not in FINISHED.findall(report)
    ]
    rows = Counter()
    for match in filter(None, map(outcomes.QT_RESULT.fullmatch, report.splitlines())):
        kind, function, tail = match.groups()
        if not function.endswith(('::initTestCase', '::cleanupTestCase')):
            case = outcomes.reported_case(function, tail, listed)[0]
            rows[case] += 1
            if outcomes.QT_STATUS.get(kind) == 'skipped':
                problems.append(f'{case} was skipped')
    planned = Counter(listed)
    return problems + [
        f'{case} is listed {planned[case]} times and has {rows[case]} results'
        for case in sorted(rows.keys() | planned.keys())
        if (planned[case], rows[case]) != (1, 1)
    ]


def main(binary: str) -> int:
    """Keep the companion suite and preserve the original exit for every other failure."""
    listed = outcomes.qt_listing(binary, [], [])[0]
    with subprocess.Popen(
        [binary], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace'
    ) as process:
        lines = []
        for line in process.stdout or ():
            print(line, end='', flush=True)
            lines.append(line)
        status = process.wait()
    report = ''.join(lines)
    platform = {'linux': 'Linux', 'darwin': 'macOS', 'win32': 'Windows'}.get(sys.platform)
    found = listed_failures(report, status, known_reds.read(), platform)
    if status and not found:
        return status if status > 0 else 128 - status
    for node, entry in found:
        print(f'KNOWN RED: {node}, expires {entry.expires}: {entry.reason}')
    for problem in (problems := unproven(report, listed)):
        print(f'not proven: {problem}')
    return int(bool(problems))


if __name__ == '__main__':
    sys.exit(main(sys.argv[1]))
