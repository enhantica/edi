# SPDX-License-Identifier: BSD-3-Clause
"""The C++ test programs' case lists and outcomes, in the form every part uses (ADR-0145).

python3 tools/ci/cpp_outcomes.py list BINARY PART FILE   add the program's cases to FILE
python3 tools/ci/cpp_outcomes.py record RAW PART         RAW is what EDI_CPP_OUTCOMES wrote
python3 tools/ci/cpp_outcomes.py known RAW               exit 0 if RAW failed only known reds
"""

from __future__ import annotations

import subprocess
import sys
import xml.etree.ElementTree as ET  # noqa: S405 - reads our own program's output
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import known_reds
import outcomes


def name(source: str, case: str) -> str:
    """`tests/unit/cpp/test_x.cpp::the case`, whatever folder it was compiled in."""
    path = source.replace('\\', '/')
    return f'{path[path.rfind("tests/") :] if "tests/" in path else path}::{case}'


def listed(binary: str) -> list[tuple[str, bool]]:
    """Every case the program knows. One marked to be skipped does not apply."""
    done = subprocess.run(
        [binary, '--list-test-cases', '--reporters=xml'],
        capture_output=True,
        text=True,
        encoding='utf-8',
        timeout=120,
        check=True,
    )
    cases = ET.fromstring(done.stdout).iter('TestCase')  # noqa: S314 - our own program's output
    return [
        (name(c.attrib['filename'], c.attrib['name']), c.get('skipped') != 'true') for c in cases
    ]


def record(raw: Path, target: outcomes.Writer) -> None:
    """Copy the program's own lines. A case without an end line stays unfinished."""
    notes: list[str] = []
    for line in raw.read_text(encoding='utf-8', errors='replace').splitlines():
        kind, _, rest = line.partition('\t')
        if kind == 'start':
            notes = []
            target.start(name(*rest.split('\t', 1)))
        elif kind in {'passed', 'failed'}:
            test, _, seconds = rest.rpartition('\t')
            text = '\n'.join(notes) or 'the program names no failed check'
            target.end(
                name(*test.split('\t', 1)), kind, float(seconds), text if kind == 'failed' else ''
            )
        else:
            notes.append(rest if kind == 'note' else line)


def only_known(raw: Path) -> bool:
    """Whether cases ran, each that started ended, and each failure is listed for this platform."""
    platform = outcomes.platform()
    listed = {test for test, red in known_reds.read().items() if platform in red.platforms}
    started, ended, failed = set(), set(), []
    for line in raw.read_text(encoding='utf-8', errors='replace').splitlines():
        kind, _, rest = line.partition('\t')
        if kind == 'start':
            started.add(name(*rest.split('\t', 1)))
        elif kind in {'passed', 'failed'}:
            test = name(*rest.rpartition('\t')[0].split('\t', 1))
            ended.add(test)
            if kind == 'failed':
                failed.append(test)
    unknown = [test for test in failed if test not in listed]
    for test in unknown:
        print(f'cpp-outcomes: not a known red here: {test}')
    return bool(ended) and started <= ended and not unknown


def main(argv: list[str]) -> int:
    if len(argv) == 4 and argv[0] == 'list':
        rows = listed(argv[1])
        outcomes.append_list(argv[3], argv[2], rows)
        print(f'outcomes: listed {len(rows)} tests of {argv[2]}')
        return 0 if rows else 1
    if len(argv) == 3 and argv[0] == 'record':
        target = outcomes.writer(argv[2])
        if target and Path(argv[1]).is_file():
            record(Path(argv[1]), target)
        return 0
    if len(argv) == 2 and argv[0] == 'known':
        return 0 if Path(argv[1]).is_file() and only_known(Path(argv[1])) else 1
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
