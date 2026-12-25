# SPDX-License-Identifier: BSD-3-Clause
"""The system parts take whole files, and every test runs in exactly one part."""

import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))

from tools.ci import system_split  # noqa: E402

pytest_plugins = ['pytester']


def names(file, count):
    return [f'tests/system/py/{file}.py::test_{number}' for number in range(count)]


def test_every_test_is_in_one_part_and_shared_builders_stay_together():
    a, b, long, builder, rest = (
        names('test_a', 3),
        names('test_b', 2),
        names('test_long', 40),
        names('test_builder', 40),
        names('test_rest', 5),
    )
    tests = [*a, *b, *long, *builder, *rest]
    seconds = dict.fromkeys(tests, 10.0)
    files = [['tests/system/py/test_b.py', 'tests/system/py/test_a.py']]
    parts = system_split.split(tests, seconds, 4, files, {'tests/system/py/test_builder.py'})
    assert sorted(test for part in parts for test in part) == sorted(tests)
    homes = [{test.split('::')[0] for test in part} for part in parts]
    assert [sum(builder[0].split('::')[0] in home for home in homes)] == [1]
    assert sum(long[0].split('::')[0] in home for home in homes) == 2
    shared = next(part for part in parts if b[0] in part)
    start = shared.index(b[0])
    assert shared[start : start + 5] == [*b, *a]


def test_a_test_with_no_recorded_time_counts_as_the_average():
    tests = [*names('test_slow', 1), *names('test_new', 1), *names('test_fast', 2)]
    parts = system_split.split(tests, {tests[0]: 30.0, tests[2]: 1.0, tests[3]: 1.0}, 2, [], set())
    assert parts[0] == [tests[0]]
    assert sorted(parts[1]) == sorted(tests[1:])


def test_the_committed_lists_name_files_that_exist():
    together, whole = system_split.whole_files()
    assert all(len(files) > 1 for files in together)
    assert {path for files in together for path in files} <= whole


@pytest.mark.parametrize('part', [1, 2])
def test_pytest_runs_only_this_part(pytester, monkeypatch, part):
    pytester.makepyfile(test_one='def test_x(): pass', test_two='def test_y(): pass')
    monkeypatch.setenv('EDI_SYSTEM_PART', f'{part}/2')
    monkeypatch.setenv('EDI_SYSTEM_SECONDS', 'absent.json')
    monkeypatch.setattr(system_split, 'whole_files', lambda: ([], set()))
    result = pytester.runpytest_inprocess('-p', 'tools.ci.system_split')
    result.assert_outcomes(passed=1, deselected=1)


def test_a_file_time_stands_for_its_tests_and_counts_in_the_average():
    tests = [*names('test_slow', 1), *names('test_filed', 6), *names('test_new', 2)]
    seconds = {tests[0]: 12.0, 'tests/system/py/test_filed.py': 1.0}
    parts = system_split.split(tests, seconds, 2, [], set())
    assert parts[0] == [tests[0]]
    assert sorted(parts[1]) == sorted(tests[1:])
