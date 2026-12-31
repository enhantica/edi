# SPDX-License-Identifier: BSD-3-Clause
"""Run the native scan/save suites and recognize their exact registered failures."""

import re
import subprocess
import sys

import known_reds

SOURCE = 'app/tests/scan_save_tests.cpp'
FAILURE = re.compile(r'^FAIL!\s*: (ScanSaveTests::\w+)\(\) (.*)$')
LOCATION = re.compile(r'\s*Loc: \[(?:.*[/\\])?(app/tests/scan_save_tests\.cpp\(\d+\))\]$')
FINISHED = re.compile(r'^\*+ Finished testing of (\w+) \*+$', re.MULTILINE)
TOTALS = re.compile(r'^Totals: \d+ passed, (\d+) failed,', re.MULTILINE)


def listed_failures(
    report: str, status: int, entries: dict[str, known_reds.KnownRed], platform: str | None
) -> list[tuple[str, known_reds.KnownRed]]:
    """Only a complete pair of suites with one registered assertion per failed case qualifies."""
    if status <= 0 or FINISHED.findall(report) != ['ScanSaveTests', 'SetAsideFolderTests']:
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


def main(binary: str) -> int:
    """Keep the companion suite and preserve the original exit for every other failure."""
    with subprocess.Popen(
        [binary], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace'
    ) as process:
        lines = []
        for line in process.stdout or ():
            print(line, end='', flush=True)
            lines.append(line)
        status = process.wait()
    if status == 0:
        return 0
    platform = {'linux': 'Linux', 'darwin': 'macOS', 'win32': 'Windows'}.get(sys.platform)
    if found := listed_failures(''.join(lines), status, known_reds.read(), platform):
        for node, entry in found:
            print(f'KNOWN RED: {node}, expires {entry.expires}: {entry.reason}')
        return 0
    return status if status > 0 else 128 - status


if __name__ == '__main__':
    sys.exit(main(sys.argv[1]))
