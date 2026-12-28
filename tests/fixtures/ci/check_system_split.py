# SPDX-License-Identifier: BSD-3-Clause
"""The system parts take whole files, and every test runs in exactly one part."""

import json
import os
import shutil
import subprocess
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


def test_repeated_cif_part_collects_the_same_cases_after_the_cache_changes(tmp_path):
    groups_file = ROOT / 'tests/test-groups.json'
    files = json.loads(groups_file.read_text())['groups']['weekly-only']['paths']
    expected = set()
    for file in files:
        path = tmp_path / file
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('def test_a(): pass\ndef test_b(): pass\n')
        expected.update(f'{file}::{case}' for case in ('test_a', 'test_b'))
    shutil.copyfile(groups_file, tmp_path / 'tests/test-groups.json')
    tools = tmp_path / 'tools/ci'
    tools.mkdir(parents=True)
    for name in ('selector_files.py', 'ci-shards.json'):
        shutil.copyfile(ROOT / 'tools/ci' / name, tools / name)
    (tmp_path / 'conftest.py').write_text(
        'def pytest_addoption(parser):\n'
        '    parser.addoption("--durations-path")\n'
        '    parser.addoption("--store-durations", action="store_true")\n'
    )

    cache = tmp_path / 'build/test-durations.json'
    env = {
        **os.environ,
        'PATH': os.pathsep.join((str(Path(sys.executable).parent), os.environ['PATH'])),
        'PYTHONPATH': str(ROOT),
        'PYTEST_DISABLE_PLUGIN_AUTOLOAD': '1',
        'PYTEST_ADDOPTS': '--collect-only',
        'EDI_TEST_DURATIONS': str(cache),
        'EDI_TEST_LIST': '',
        'EDI_OUTCOMES': '',
    }

    def collect(part, attempt):
        result = subprocess.run(
            ['bash', str(ROOT / 'tools/ci/system-tests-part.sh'), str(part), '2', 'cif'],
            cwd=tmp_path,
            env={**env, 'GITHUB_RUN_ATTEMPT': str(attempt)},
            capture_output=True,
            text=True,
            check=False,
            timeout=10,
        )
        assert result.returncode == 0, 'The CIF runner must collect a part: ' + result.stderr
        return [line for line in result.stdout.splitlines() if line.startswith('tests/')]

    first, second = collect(1, 1), collect(2, 1)
    assert first and second and sorted(first + second) == sorted(expected), (
        'The first attempt must assign every CIF case to exactly one part'
    )
    cache.write_text(json.dumps({second[0]: 100.0}))
    assert collect(1, 2) == first, 'New durations must leave a repeated CIF part unchanged'
