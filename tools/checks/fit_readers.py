#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""What may read the recorded fit's fields (edi ADR-0154).

The record is of the values a project holds only for some fits, and of one experiment only for some
of those. core/src/fit_reading.cpp answers whose outcome and numbers they are, and whatever shows,
exports or judges a fit asks it. The files below also touch the fields: they read, write, copy or
compare the project file's record, or make it from a fit. Each is listed with the number of lines
that do, so a new line anywhere fails here and is either sent to fit_reading.hpp or added with
its reason.

This is an inventory: it counts matching lines and proves nothing about them. It does not see a
read through a copy or an alias, one split over two lines, one by tag or from Python or QML, nor
one use exchanged for another in a listed file. A review of the listed lines and the tests of the
shown values decide whether each reads the right fit.

Usage: fit_readers.py               check the tree
       fit_readers.py --self-test   plants a new reader to be refused
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FOLDERS = ('core/src', 'core/include', 'app/src', 'lib', 'cli')
# The fields that say how a fit ended or how good it is. Correlations, the scan's results by file
# and the undetermined parameters are looked up by name and say nothing of the kind.
FIELDS = re.compile(
    r'\bfit_result\s*(?:\.|->)\s*(?:held|of_own_values|result_kind|success|message|scope|exit_reason'
    r'|iterations|fitting_time|reduced_chi_square|objective_\w+|n_\w+|degrees_of_freedom|prof_\w+'
    r'|stopping_\w+|last_shift_su)\b'
    r'|\b(?:fit_share_held|of_own_values)\s*\('
    r'|(?:\.|->)\s*(?:fit_exit_reason|fit_prof_\w+|fit_chi_square|fit_n_data_points)\b'
    r'|\bFitResultRecord\s*&|&\s*\w+\s*=\s*[^;=]*\bfit_result\s*;'
)
OWN = 'core/src/fit_reading.cpp'
ALLOWED = {
    'app/src/demo_driver.cpp': (1, 'the demo waits for a held fit'),
    'app/src/fit_view_model.cpp': (1, 'the undetermined parameters, and the id of a held result'),
    'app/src/fit_view_model.hpp': (1, 'the id of a held result'),
    'app/src/project_view_model.cpp': (2, "a scan's correlations by file"),
    'app/src/tab_content_observer.cpp': (1, 'the correlations by file'),
    'core/include/edi/edit.hpp': (2, 'the edit history keeps the record'),
    'core/include/edi/io.hpp': (2, "a scan's results by file"),
    'core/include/edi/model.hpp': (4, 'the fields themselves'),
    'core/include/edi/report.hpp': (3, 'which parameters the fit left undetermined'),
    'core/src/adapter.cpp': (52, 'the record to and from crysta, as a fit makes it, what it lost, whose points changed'),
    'core/src/assistant.cpp': (2, 'the objective of the trial it just fitted'),
    'core/src/fit_job.cpp': (1, 'adds the id to the result it just fitted'),
    'core/src/fit_policy.cpp': (5, 'makes the record of an independent fit'),
    'core/src/fit_sequence.cpp': (11, 'the report and the judgement of the stages it just fitted'),
    'core/src/history.cpp': (3, 'Undo compares and restores the record'),
    'core/src/io.cpp': (64, 'reads, writes and compares the project file'),
    'core/src/report.cpp': (3, 'which parameters the fit left undetermined'),
    'core/src/report_model.cpp': (
        6,
        "the stopping details of the values' own fit and its points without data",
    ),
}


def code(text: str) -> str:
    """The text without comments and string literals, its lines kept."""
    pattern = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"', re.DOTALL)
    return pattern.sub(lambda match: '\n' * match.group(0).count('\n'), text)


def readers(files: dict[str, str]) -> dict[str, list[int]]:
    found = {}
    for name, text in sorted(files.items()):
        lines = [
            number for number, line in enumerate(code(text).splitlines(), 1) if FIELDS.search(line)
        ]
        if lines and name != OWN:
            found[name] = lines
    return found


def problems(files: dict[str, str]) -> list[str]:
    found = readers(files)
    out = []
    for name in sorted(found.keys() | ALLOWED.keys()):
        lines = found.get(name, [])
        allowed = ALLOWED.get(name, (0, ''))[0]
        if len(lines) > allowed:
            out.append(
                f"{name}: {len(lines)} lines read or write the recorded fit's fields, {allowed} "
                f'are listed (lines {", ".join(map(str, lines))}); ask fit_reading.hpp, or list '
                'the line in tools/checks/fit_readers.py with its reason'
            )
        elif len(lines) < allowed:
            out.append(f'{name}: {len(lines)} lines, {allowed} are listed; lower the number')
    return out


def tree() -> dict[str, str]:
    return {
        path.relative_to(ROOT).as_posix(): path.read_text(encoding='utf-8')
        for folder in FOLDERS
        for path in (ROOT / folder).rglob('*')
        if path.suffix in {'.cpp', '.hpp', '.h'} and path.is_file()
    }


def self_test() -> int:
    files = tree()
    planted = 'app/src/planted.cpp'
    for line in (
        'auto x = project.fit_result.exit_reason;',
        'if (experiment->fit_share_held()) shown();',
        'const auto rwp = bank.fit_prof_wr_factor;',
        'const edi::FitResultRecord& record = project.fit_result;',
    ):
        if not any(planted in each for each in problems({**files, planted: line})):
            print(f'fit_readers self-test: not refused: {line}')
            return 1
    print('fit_readers self-test: every planted reader is refused')
    return 0


def main() -> int:
    if '--self-test' in sys.argv[1:]:
        return self_test()
    found = problems(tree())
    print('\n'.join(found) or f'fit_readers: {len(ALLOWED)} files besides {OWN} use the record')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
