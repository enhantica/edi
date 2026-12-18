# SPDX-License-Identifier: BSD-3-Clause
"""How each test program's result becomes one outcome, and how a run's lists are read."""

import json
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/ci'))

import cpp_outcomes  # noqa: E402
import outcomes  # noqa: E402
import qt_tier  # noqa: E402
import run_report  # noqa: E402

pytest_plugins = ['pytester']

# Written by hand in the form of Qt Test's text report.
QT = """********* Start testing of edi_app *********
PASS   : edi_app::Tabs::initTestCase()
PASS   : edi_app::Tabs::test_rows(one)
QDEBUG : edi_app::Tabs::test_rows(two) qml: opened
FAIL!  : edi_app::Tabs::test_rows(two) Compared values are not the same
   Actual   (): 3
   Expected (): 4
   Loc: [tests/unit/app/tst_tabs.qml(12)]
PASS   : edi_app::Tabs::test_rows(three)
XFAIL  : edi_app::Tabs::test_known() not yet
PASS   : edi_app::Tabs::test_known()
SKIP   : edi_app::Tabs::test_sound() no device
PASS   : edi_app::Tabs::cleanupTestCase()
Totals: 6 passed, 1 failed, 1 skipped, 0 blacklisted, 20ms
"""


def test_one_failed_data_row_fails_its_function():
    found, ended = qt_tier.parse(QT)
    assert ended
    outcome, message = found['Tabs::test_rows']
    assert outcome == 'failed'
    assert message.startswith('(two) Compared values')
    assert 'Expected (): 4' in message
    assert found['Tabs::test_known'][0] == 'passed'
    assert found['Tabs::test_sound'] == ('skipped', '() no device\n')


def test_a_report_without_its_last_line_is_not_complete():
    cut = QT[: QT.index('PASS   : edi_app::Tabs::test_rows(three)')]
    assert qt_tier.parse(cut)[1] is False


def record(tmp_path, text):
    path = tmp_path / 'part.jsonl'
    path.write_text(text, encoding='utf-8')
    return outcomes.read(path)


def test_a_started_test_without_an_end_is_unfinished(tmp_path, monkeypatch):
    monkeypatch.setenv('EDI_OUTCOME_PLATFORM', 'Linux')
    raw = tmp_path / 'raw'
    raw.write_text(
        'start\t/w/tests/unit/cpp/test_a.cpp\tgood\npassed\t/w/tests/unit/cpp/test_a.cpp\tgood\t0.5\n'
        'start\tC:\\w\\tests\\unit\\cpp\\test_a.cpp\tbad\nnote\ta.cpp:3: x==4\n'
        'failed\tC:\\w\\tests\\unit\\cpp\\test_a.cpp\tbad\t0.1\nstart\t/w/tests/unit/cpp/b.cpp\tcrash\n',
        encoding='utf-8',
    )
    cpp_outcomes.record(raw, outcomes.Writer(tmp_path, 'cpp unit'))
    part = outcomes.read(tmp_path / 'cpp-unit.jsonl')
    assert {row['id']: (row['outcome'], row['message']) for row in part['outcomes']} == {
        'tests/unit/cpp/test_a.cpp::good': ('passed', ''),
        'tests/unit/cpp/test_a.cpp::bad': ('failed', 'a.cpp:3: x==4'),
        'tests/unit/cpp/b.cpp::crash': ('unfinished', 'the part stopped while this test ran'),
    }


def test_a_line_cut_by_a_lost_machine_ends_the_record(tmp_path):
    part = record(
        tmp_path,
        '{"platform": "Linux", "part": "core", "attempt": 1}\n{"start": "a"}\n{"id": "a", "ou',
    )
    assert [row['outcome'] for row in part['outcomes']] == ['unfinished']


def test_pytest_outcomes(pytester, monkeypatch):
    pytester.makepyfile("""
        import pytest
        def test_good(): pass
        def test_bad(): assert 1 == 2
        @pytest.mark.skip(reason='not here')
        def test_skip(): pass
        @pytest.mark.xfail
        def test_known(): assert False
        @pytest.fixture
        def ends_badly():
            yield
            raise RuntimeError('teardown broke')
        def test_teardown(ends_badly): pass
        def test_inner():
            import os
            assert not {'EDI_OUTCOMES', 'EDI_OUTCOME_PART', 'EDI_TEST_LIST'} & os.environ.keys()
    """)
    monkeypatch.setenv('PYTHONPATH', str(ROOT))
    monkeypatch.setenv('EDI_OUTCOME_PLATFORM', 'Linux')
    monkeypatch.setenv('EDI_OUTCOME_PART', 'core')
    monkeypatch.setenv('EDI_TEST_LIST', str(pytester.path / 'list.jsonl'))
    pytester.runpytest_subprocess('-p', 'tools.ci.outcomes', '--collect-only')
    listed = [json.loads(line) for line in (pytester.path / 'list.jsonl').read_text().splitlines()]
    assert {row['id'].partition('::')[2]: row['applicable'] for row in listed} == {
        'test_good': True,
        'test_bad': True,
        'test_skip': False,
        'test_known': True,
        'test_teardown': True,
        'test_inner': True,
    }
    monkeypatch.delenv('EDI_TEST_LIST')
    monkeypatch.setenv('EDI_OUTCOMES', str(pytester.path / 'out'))
    pytester.runpytest_subprocess('-p', 'tools.ci.outcomes')
    part = outcomes.read(pytester.path / 'out/core.jsonl')
    assert {row['id'].partition('::')[2]: row['outcome'] for row in part['outcomes']} == {
        'test_good': 'passed',
        'test_bad': 'failed',
        'test_skip': 'skipped',
        'test_known': 'passed',
        'test_teardown': 'failed',
        'test_inner': 'passed',
    }


def test_the_job_limit_stops_pytest_in_time(pytester, monkeypatch):
    pytester.makepyfile('import time\ndef test_a(): time.sleep(1)\ndef test_b(): pass')
    monkeypatch.setenv('PYTHONPATH', str(ROOT))
    monkeypatch.setenv('EDI_OUTCOME_PART', 'core 1/1')
    monkeypatch.setenv('EDI_OUTCOMES', str(pytester.path / 'out'))
    monkeypatch.setenv('EDI_JOB_DEADLINE', '1')
    done = pytester.runpytest_subprocess('-p', 'tools.ci.outcomes')
    part = outcomes.read(pytester.path / 'out/core-1-1.jsonl')
    assert done.ret == 2
    assert len(part['outcomes']) < 2


def test_a_new_attempt_of_the_build_replaces_its_list(tmp_path):
    row = {'platform': 'Linux', 'part': 'core', 'applicable': True}
    for attempt, name in ((9, 'old'), (10, 'new')):
        folder = tmp_path / f'tests-Linux-{attempt}'
        folder.mkdir()
        (folder / 'Linux.jsonl').write_text(json.dumps({'id': name, **row}) + '\n')
    assert [row['id'] for row in run_report.gather(tmp_path)[0]] == ['new']


def test_a_file_that_skips_itself_stands_for_its_tests():
    row = {'part': 'system', 'applicable': False}
    expected = [
        {'id': 'tests/a.py::one', 'platform': 'Linux', 'part': 'system', 'applicable': True},
        {'id': 'tests/a.py', 'platform': 'macOS', **row},
        {'id': 'tests/b.py', 'platform': 'macOS', **row},
    ]
    assert [(r['platform'], r['id']) for r in run_report.expand_files(expected)] == [
        ('Linux', 'tests/a.py::one'),
        ('macOS', 'tests/a.py::one'),
        ('macOS', 'tests/b.py'),
    ]


@pytest.mark.parametrize('passes', [True, False])
def test_crysta_lines_are_withheld_from_a_message(tmp_path, monkeypatch, passes):
    class Known:
        @staticmethod
        def quoted_in_line(line):
            return passes and b'secret' in line

    monkeypatch.setattr(outcomes, 'source', Known)
    target = outcomes.Writer(tmp_path, 'core')
    target.start('a')
    target.end('a', 'failed', 1, 'first\nE  secret line\nlast')
    message = outcomes.read(tmp_path / 'core.jsonl')['outcomes'][0]['message']
    middle = '[source line withheld]' if passes else 'E  secret line'
    assert message == f'first\n{middle}\nlast'
