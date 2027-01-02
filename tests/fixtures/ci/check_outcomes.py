# SPDX-License-Identifier: BSD-3-Clause
"""How each test program's result becomes one outcome, and how a run's lists are read."""

import json
import os
import re
import subprocess
import sys
import time
import tomllib
from collections import Counter
from datetime import date
from pathlib import Path
from types import SimpleNamespace

import pytest
import yaml

ROOT = Path(__file__).resolve().parents[3]
GROUPS = ROOT / 'tests/test-groups.json'
sys.path[:0] = [str(ROOT / 'tools/ci'), str(ROOT)]

import ci_shard  # noqa: E402
import cpp_outcomes  # noqa: E402
import known_reds  # noqa: E402
import outcomes  # noqa: E402
import qt_tier  # noqa: E402
import run_report  # noqa: E402
import scan_save_outcomes  # noqa: E402

from tools.ci import app_test_shard  # noqa: E402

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

    # The width overflow alone is listed. An earlier or later Qt warning in
    # the same function must still fail, even with no test-file location.
    case = qt_tier.CASES / 'tst_table_geometry.qml'
    function = 'RenderedTableGeometry::test_ordinary_datablock_names_at_minimum_width'
    nodeid = qt_tier.name(case, function)
    width = (
        f"FAIL!  : edi_app::{function}() 'The header cell experiments.header.instrument "
        "overflows the minimum-width table: 388.96 in 332 px' returned FALSE. ()\n"
        '   Loc: [tests/unit/app/tst_table_geometry.qml(842)]\n'
    )
    warning = (
        f"FAIL!  : edi_app::{function}() 'Binding loop detected for property ruledWidths'\n"
        '   Loc: [qrc:/DataTable.qml(12)]\n'
    )
    width_message = qt_tier.parse(width)[0][function][1]
    listed = known_reds.KnownRed(
        'owner',
        'overflow',
        date(2027, 1, 15),
        ('Linux',),
        error=known_reds.qml_identity(width_message),
        single_failure=True,
    )
    for report, expected in ((width, True), (warning + width, False), (width + warning, False)):
        (outcome, message) = qt_tier.parse(report)[0][function]
        assert (
            qt_tier.all_listed(case, {function: (outcome, message, 0)}, {nodeid: listed})
            == expected
        ), 'The Qt part accepts only the listed overflow on its own'
        assert (
            known_reds.row_matches(listed, {'id': nodeid, 'outcome': outcome, 'message': message})
            == expected
        ), 'The stored Qt outcome leaves any additional failure unlisted'


def test_native_scan_save_known_red_needs_both_suites_and_the_exact_failure():
    failure = (
        'FAIL!  : ScanSaveTests::heldScale() Wrong scale (0.25)\n'
        '   Loc: [/checkout/app/tests/scan_save_tests.cpp(42)]\n'
    )
    complete = (
        failure + 'Totals: 99 passed, 1 failed, 0 skipped, 0 blacklisted, 20ms\n'
        '********* Finished testing of ScanSaveTests *********\n'
        'Totals: 7 passed, 0 failed, 0 skipped, 0 blacklisted, 2ms\n'
        '********* Finished testing of SetAsideFolderTests *********\n'
    )
    node = 'app/tests/scan_save_tests.cpp::ScanSaveTests::heldScale'
    entry = known_reds.KnownRed(
        'edi',
        'wrong scale',
        date(2027, 1, 15),
        ('Linux',),
        error='app/tests/scan_save_tests.cpp(42) Wrong scale',
        message_contains='(0.25)',
    )
    assert scan_save_outcomes.listed_failures(complete, 1, {node: entry}, 'Linux') == [
        (node, entry)
    ]
    for changed in (
        complete.replace('(42)', '(43)'),
        complete.replace('(0.25)', '(0.5)'),
        complete.replace('heldScale()', 'heldScale(other)'),
        complete.replace('Finished testing of SetAsideFolderTests', 'Stopped the other suite'),
        failure + complete,
        complete.replace('7 passed, 0 failed', '6 passed, 1 failed'),
    ):
        assert not scan_save_outcomes.listed_failures(changed, 1, {node: entry}, 'Linux')
    assert not scan_save_outcomes.listed_failures(complete, 1, {node: entry}, 'macOS')
    assert not scan_save_outcomes.listed_failures(complete, -6, {node: entry}, 'Linux')


@pytest.mark.parametrize('fault', ['', 'did not finish', 'was skipped'])
def test_a_scan_save_run_is_compared_with_its_own_list(tmp_path, capsys, fault):
    runner = tmp_path / 'edi_scan_save_tests'
    runner.write_text(
        f"""#!/usr/bin/env python3
import sys
for suite in ('ScanSaveTests', 'SetAsideFolderTests'):
    if '-datatags' in sys.argv:
        print(suite, 'saves', 'a folder (b)')
    elif suite == 'ScanSaveTests' or {fault!r} != 'did not finish':
        kind = 'SKIP' if suite != 'ScanSaveTests' and {fault!r} == 'was skipped' else 'PASS'
        print(f'{{kind}}   : {{suite}}::saves(a folder (b))')
        print(f'********* Finished testing of {{suite}} *********')
""",
        encoding='utf-8',
    )
    runner.chmod(0o755)
    assert scan_save_outcomes.main(str(runner)) == bool(fault), 'Exit zero alone is no proof'
    named = [line for line in capsys.readouterr().out.splitlines() if 'not proven' in line]
    assert (fault in named[0] and 'SetAsideFolderTests' in named[0]) if fault else not named


@pytest.mark.parametrize(
    ('second', 'expected'),
    [
        (['S::b'], []),
        (['S::b', 'S::c'], ['S::c is 0 times in its list']),
        (['S::c'], ['S::b is in no starts', 'S::c is 0 times in its list']),
    ],
    ids=['agree', 'only one start finds a case', 'the starts find different cases'],
)
def test_the_whole_list_and_the_starts_agree(monkeypatch, second, expected):
    monkeypatch.delenv('EDI_NATIVE_MACOS', raising=False)
    monkeypatch.setenv('EDI_NATIVE_LINUX', 'night')
    groups = {'body': {'part': 'assistant', 'starts': {'program': 2}}}
    monkeypatch.setattr(run_report.ci_shard, 'table', lambda: {'qt_programs': groups})
    monkeypatch.setattr(run_report.ci_shard, 'plan', lambda *_a, **_kw: [{'units': ['body']}])
    lists = {'qt_list': ['S::a'], 'qt_inventory': ['S::a', 'S::b']}, {'qt_list': second}
    parts = [
        {'platform': 'Linux', 'part': f'assistant 1/1 program start {number}', 'qt': qt}
        for number, qt in enumerate(lists, 1)
    ]
    assert run_report.qt_plan_problems(parts) == [f'Linux program: {text}' for text in expected]


def test_a_report_without_its_last_line_is_not_complete():
    cut = QT[: QT.index('PASS   : edi_app::Tabs::test_rows(three)')]
    assert qt_tier.parse(cut)[1] is False


LOADS = '********* Start testing of edi_app *********\nTabs::test_rows()\nTabs::test_known()\n'
# What Qt 6.11 prints for a file with the same import twice, and exits 1.
BROKEN = """********* Start testing of edi_app *********
QWARN  : edi_app::tst_broken::compile()
  /w/tests/unit/app/tst_broken.qml produced 1 error(s):
FAIL!  : edi_app::tst_broken::compile() Script import qualifiers must be unique.
   Loc: [/w/tests/unit/app/tst_broken.qml(9)]
Totals: 0 passed, 1 failed, 0 skipped, 0 blacklisted, 3ms
********* Finished testing of edi_app *********
"""


@pytest.fixture
def screen_files(tmp_path, monkeypatch):
    """Two screen test files, of which one does not load, and a runner that answers for both."""
    folder = tmp_path / 'tests/unit/app'
    folder.mkdir(parents=True)
    files = [folder / 'tst_broken.qml', folder / 'tst_tabs.qml']
    for path in files:
        path.write_text('', encoding='utf-8')
    monkeypatch.setattr(qt_tier, 'ROOT', tmp_path)

    def answer(command, **_options):
        broken = 'tst_broken.qml' in command[2]
        return subprocess.CompletedProcess(command, int(broken), BROKEN if broken else LOADS, '')

    monkeypatch.setattr(qt_tier.subprocess, 'run', answer)
    return files


def test_a_screen_file_that_does_not_load_is_one_test_of_the_list(screen_files):
    assert qt_tier.listing('runner', screen_files) == [
        ('tests/unit/app/tst_broken.qml::tst_broken::compile', True),
        ('tests/unit/app/tst_tabs.qml::Tabs::test_rows', True),
        ('tests/unit/app/tst_tabs.qml::Tabs::test_known', True),
    ], 'One file that does not load must not take the other files off the list'


def test_a_runner_that_loads_no_screen_file_ends_the_list(screen_files):
    with pytest.raises(SystemExit, match='no function of any file'):
        qt_tier.listing('runner', screen_files[:1])


def test_a_screen_file_that_does_not_load_is_one_red_of_its_part(
    screen_files, tmp_path, monkeypatch
):
    monkeypatch.setenv('EDI_OUTCOME_PLATFORM', 'Linux')
    target = outcomes.Writer(tmp_path, 'qt 1/1')
    assert qt_tier.run('runner', (screen_files[0], 0, 1), target, {}) == (1, False), (
        'A screen file that does not load must leave its part red and let it go on'
    )
    (row,) = outcomes.read(tmp_path / 'qt-1-1.jsonl')['outcomes']
    assert (row['id'], row['outcome']) == (
        'tests/unit/app/tst_broken.qml::tst_broken::compile',
        'failed',
    ), 'The red must carry the same name as the entry of the list'
    assert 'Script import qualifiers must be unique' in row['message'], (
        'The report must say why the file does not load'
    )
    assert row['error'] == (
        'tests/unit/app/tst_broken.qml(9) () Script import qualifiers must be unique.'
    ), 'The red must name the line at which the file does not load'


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


@pytest.mark.parametrize(
    ('failures', 'status', 'good'),
    [
        (1, 1, True),
        (1, 139, False),  # a known red, then a signal after the last case
        (1, 3, False),
        (0, 139, False),  # every case passed, then a signal
        (0, 1, False),
    ],
)
def test_a_program_that_ends_badly_by_itself_is_red(
    tmp_path, monkeypatch, capsys, failures, status, good
):
    monkeypatch.setattr(qt_tier, 'ROOT', tmp_path)
    monkeypatch.setattr(qt_tier, 'limits', dict)
    monkeypatch.setenv('EDI_OUTCOME_PLATFORM', 'Linux')
    end = 'failed' if failures else 'passed'
    raw = tmp_path / 'raw'
    raw.write_text(
        ''.join(
            f'start\ttests/unit/cpp/a.cpp\t{case}\n{how}\ttests/unit/cpp/a.cpp\t{case}\t0.1\n'
            for case, how in (('good', 'passed'), ('listed', end))
        ),
        encoding='utf-8',
    )

    class Listed:
        platforms = ('Linux',)

        @staticmethod
        def matches(*_identity):
            return True

    node = 'tests/unit/app/tst_tabs.qml::Tabs::test_b'
    listed = {'tests/unit/cpp/a.cpp::listed': Listed(), node: Listed()}
    monkeypatch.setattr(known_reds, 'read', lambda: listed)
    assert cpp_outcomes.main(['known', str(raw), str(status)]) == (0 if good else 1)
    said = capsys.readouterr().out
    assert (f'exit {status} is not explained by its {failures} failed cases' in said) != good

    case = tmp_path / 'tests/unit/app/tst_tabs.qml'
    monkeypatch.setattr(qt_tier, 'functions', lambda *_: ['Tabs::test_a', 'Tabs::test_b'])

    def answer(command, **_options):
        Path(command[4].removesuffix(',txt')).write_text(
            'PASS   : edi_app::Tabs::test_a()\n'
            f'{"FAIL! " if failures else "PASS  "} : edi_app::Tabs::test_b()\n'
            f'Totals: {2 - failures} passed, {failures} failed, 0 skipped, 0 blacklisted, 5ms\n',
            encoding='utf-8',
        )
        return subprocess.CompletedProcess(command, status)

    monkeypatch.setattr(qt_tier.subprocess, 'run', answer)
    assert qt_tier.run('runner', (case, 0, 1), None, listed) == (2, good)
    said = capsys.readouterr().out
    assert f'tst_tabs.qml  exited {status}' in said
    assert ('which its failed cases do not explain' in said) != good


@pytest.mark.parametrize('mode', ['cut', 'late', 'setup', 'complete', 'cleanup', 'unstarted'])
def test_report_counts_native_programs_cut_after_listing(tmp_path, monkeypatch, capsys, mode):
    runner = tmp_path / 'edi_online_search_tests'
    runner.write_text(
        """#!/usr/bin/env python3
import os
import signal
import sys
import time

if '-datatags' in sys.argv:
    print('OnlineSearchMore fetch (first) choice')
    print('OnlineSearchMore fetch later')
    print('OnlineSearchMore page')
    sys.exit(0)

mode = os.environ['NATIVE_CONTROL']
if mode == 'setup':
    print('FAIL!  : OnlineSearchMore::initTestCase() setup failed')
    sys.exit(1)
print('INFO   : OnlineSearchMore::fetch() entering', flush=True)
print('PASS   : OnlineSearchMore::fetch((first) choice)', flush=True)
if mode == 'cut':
    os.kill(os.getpid(), signal.SIGTERM)
if mode == 'late':
    time.sleep(60)
print('PASS   : OnlineSearchMore::fetch(later)')
print('INFO   : OnlineSearchMore::page() entering')
print('PASS   : OnlineSearchMore::page()')
if mode == 'cleanup':
    print('FAIL!  : OnlineSearchMore::cleanupTestCase() cleanup failed')
    sys.exit(1)
""",
        encoding='utf-8',
    )
    runner.chmod(0o755)
    monkeypatch.setenv('EDI_OUTCOME_PLATFORM', 'Linux')
    monkeypatch.setenv('EDI_OUTCOME_PART', 'assistant controls 2/5')
    monkeypatch.setenv('EDI_OUTCOMES', str(tmp_path / 'outcomes-Linux-test-2-1'))
    monkeypatch.setenv('NATIVE_CONTROL', mode)
    assert outcomes.main(['qt-list', str(runner)]) == 0, 'List the whole program before it runs'
    if mode == 'late':
        monkeypatch.setenv('EDI_JOB_DEADLINE', str(time.time() + 1))
    if mode != 'unstarted':
        status = outcomes.main(['qt-run', str(runner)])
        assert (status == 0) == (mode == 'complete'), 'The wrapper preserves the program result'

    monkeypatch.setattr(run_report, 'bind', lambda records, *_: (records, []))
    args = SimpleNamespace(outcomes=tmp_path, one_platform=True, previous='', save='', summary='')
    status = run_report.report_outcomes(args, [], [])
    report = capsys.readouterr().out
    assert (status == 0) == (mode == 'complete'), (
        'Only the fully counted program passes the report'
    )
    if mode == 'cut':
        assert (
            'did not finish. these rows have no result: '
            'OnlineSearchMore::fetch[later], OnlineSearchMore::page' in report
        ), 'Keep the recorded exact tag and name both missing rows of the cut start'
    elif mode == 'late':
        kept = outcomes.read(next((tmp_path / 'outcomes-Linux-test-2-1').iterdir()))['outcomes']
        assert {row['id']: row['outcome'] for row in kept} == {
            'OnlineSearchMore::fetch[(first) choice]': 'passed',
            'OnlineSearchMore::fetch[later]': 'unfinished',
            'OnlineSearchMore::page': 'not run',
        }, 'The job limit stops the program and names each case it did not reach'
        assert 'OnlineSearchMore::page' in report, 'and the report names them'
    elif mode in {'setup', 'unstarted'}:
        assert 'these rows have no result: OnlineSearchMore::fetch[(first) choice]' in report, (
            'All listed rows remain expected when the body never starts'
        )
    if mode != 'complete':
        assert 'Linux assistant controls 2/5 edi_online_search_tests start 1:' in report, (
            'The affected platform, part, program and start have a red line of their own'
        )
    if mode == 'unstarted':
        assert 'did not start' in report, 'Distinguish a program start the step never reached'
    if mode == 'cleanup':
        assert 'start 1: exited 1' in report, 'A nonzero end remains red when all bodies finished'


def test_the_shard_plan_requires_a_missing_native_start(monkeypatch):
    monkeypatch.setenv('EDI_NATIVE_MACOS', 'push')
    monkeypatch.setattr(
        run_report.ci_shard, 'plan', lambda *_args, **_kw: [{'units': ['assistant_ui']}]
    )
    prefix = 'assistant interface 1/1 edi_assistant_ui_tests start'
    parts = [
        {
            'platform': 'macOS',
            'part': f'{prefix} 1',
            'qt': {'qt_inventory': ['Suite::a', 'Suite::b'], 'qt_list': ['Suite::a']},
        },
        {'platform': 'macOS', 'part': f'{prefix} 3', 'qt': {'qt_list': ['Suite::b']}},
    ]
    assert run_report.qt_plan_problems(parts) == [f'macOS {prefix} 2: no native outcome record'], (
        'The split list requires start two even when it kept no record'
    )


@pytest.mark.parametrize('fault', ['', 'new tag', 'repeated group'])
def test_whole_native_inventory_catches_unassigned_and_repeated_cases(
    tmp_path, monkeypatch, capsys, fault
):
    runner = tmp_path / 'edi_assistant_ui_tests'
    runner.write_text(
        """#!/usr/bin/env python3
import os
import sys

function = 'fitSequenceGoesOnPastFcjFromZero'
if '--companion-suites' in sys.argv:
    cases = [('Companion', 'connects', '')]
else:
    tags = ['Show actions off', 'Show actions on']
    if os.environ.get('NATIVE_CONTROL') == 'new tag':
        tags.append('Show actions delayed')
    cases = [('Assistant', function, tag) for tag in tags]
for suite, name, tag in cases:
    if '-datatags' in sys.argv:
        print(f'{suite} {name} {tag}'.rstrip())
    elif not tag or f'{name}:{tag}' in sys.argv:
        print(f'PASS   : {suite}::{name}({tag})')
""",
        encoding='utf-8',
    )
    runner.chmod(0o755)
    records = tmp_path / 'outcomes-Linux-test-1-1'
    monkeypatch.setenv('EDI_OUTCOMES', str(records))
    monkeypatch.setenv('EDI_OUTCOME_PLATFORM', 'Linux')
    monkeypatch.setenv('EDI_NATIVE_LINUX', 'night')
    monkeypatch.setenv('NATIVE_CONTROL', fault)
    groups = {
        'ordinary': {'part': 'assistant interface', 'starts': {runner.name: 2}},
        'shown': {'part': 'assistant shown fit', 'starts': {runner.name: 1}},
    }
    monkeypatch.setattr(run_report.ci_shard, 'table', lambda: {'qt_programs': groups})
    monkeypatch.setattr(
        run_report.ci_shard, 'plan', lambda *_args, **_kw: [{'units': [unit]} for unit in groups]
    )
    function = 'fitSequenceGoesOnPastFcjFromZero'
    ending = 'off' if fault == 'repeated group' else 'on'
    for label, number, selector in (
        ('assistant interface 1/2', '1', f'{function}:Show actions off'),
        ('assistant interface 1/2', '2', '--companion-suites'),
        ('assistant shown fit 2/2', '1', f'{function}:Show actions {ending}'),
    ):
        monkeypatch.setenv('EDI_OUTCOME_PART', label)
        monkeypatch.setenv('EDI_OUTCOME_START', number)
        if label == 'assistant interface 1/2' and number == '1':
            monkeypatch.setenv('EDI_OUTCOME_QT_INVENTORY', 'companions')
        else:
            monkeypatch.delenv('EDI_OUTCOME_QT_INVENTORY', raising=False)
        assert outcomes.qt_list(str(runner), [selector]) == 0, 'Each start lists its own selection'
        assert outcomes.qt_run(str(runner), [selector]) == 0, 'Every scheduled native case passes'

    parts = [outcomes.read(path) for path in records.glob('*.jsonl')]
    assert len(parts) == 3, 'All expected numbered starts returned'
    assert all(not run_report.qt_problem(part) for part in parts), (
        'Each start would pass its own reconciliation'
    )
    inventories = [part['qt']['qt_inventory'] for part in parts if 'qt_inventory' in part['qt']]
    assert len(inventories) == 1 and 'Companion::connects' in inventories[0], (
        'The owning part retains one unfiltered inventory including the companions'
    )
    report = SimpleNamespace(
        outcomes=tmp_path, one_platform=True, previous='', save='', summary=''
    )
    monkeypatch.setattr(run_report, 'bind', lambda records, *_: (records, []))
    status = run_report.report_outcomes(report, [], [])
    output = capsys.readouterr().out
    case = f'Linux {runner.name}: Assistant::{function}'
    expected = {
        '': [],
        'new tag': [f'{case}[Show actions delayed] is in no starts'],
        'repeated group': [
            f'{case}[Show actions off] is in 2 starts',
            f'{case}[Show actions on] is in no starts',
        ],
    }
    assert status == bool(fault), 'Only exact ownership of the program cases is green'
    assert [
        line.removeprefix('no result: ')
        for line in output.splitlines()
        if line.startswith(f'no result: {case}')
    ] == expected[fault], 'The report names every missing or repeated case of the program'


def test_qt_start_does_not_inherit_the_previous_invocations_results(tmp_path, monkeypatch):
    monkeypatch.setenv('EDI_OUTCOME_PLATFORM', 'Linux')
    monkeypatch.setenv('EDI_OUTCOME_PART', 'assistant interface 1/1')
    monkeypatch.setenv('EDI_OUTCOMES', str(tmp_path))
    parts = []
    for number, tag in enumerate(('off', 'on'), 1):
        monkeypatch.setenv('EDI_OUTCOME_START', str(number))
        target = outcomes.qt_writer('edi_assistant_ui_tests')
        case = f'Suite::fit[{tag}]'
        with target.file:
            target.write({'qt_list': [case]})
            if number == 1:
                target.write({'qt_begin': 1})
                target.end(case, 'passed', 0.1)
                target.write({'qt_end': 2, 'qt_status': 0})
        parts.append(outcomes.read(target.path))
    problems, _ = run_report.account([], parts)
    assert problems == [
        (
            'Linux assistant interface 1/1 edi_assistant_ui_tests start 2: '
            'did not start. these rows have no result: Suite::fit[on]'
        )
    ], 'Completing the off-tag start cannot be mistaken for entering the on-tag start'


def test_native_skips_need_an_alternate_pass_and_cannot_replace_a_prior_pass():
    name = 'OnlineSearchMore::fetch[later]'
    skipped = {'id': name, 'outcome': 'skipped', 'duration': 0.1}
    part = {
        'platform': 'Linux',
        'part': 'assistant 1/1 start 1',
        'attempt': 1,
        'qt': {'qt_list': [name], 'qt_begin': 1, 'qt_end': 2, 'qt_status': 0},
        'outcomes': [skipped],
    }
    options = {'head': 'repair', 'expected': [], 'parts': [part], 'witnesses': [], 'previous': []}
    assert run_report.reconcile(**options) == [
        f'Linux: {name}: skipped here, and no other platform passed it'
    ], 'A native skip needs the same alternate pass as an ordinary listed test'
    alternate = {**part, 'platform': 'macOS', 'outcomes': [{**skipped, 'outcome': 'passed'}]}
    covered = {**options, 'parts': [part, alternate]}
    assert run_report.reconcile(**covered) == [], (
        'A same-run alternate pass covers the native skip'
    )
    prior = [{**skipped, 'platform': 'Linux', 'outcome': 'passed'}]
    assert run_report.reconcile(**{**covered, 'previous': prior}) == [
        f'Linux: {name}: skipped here, and passed here in the last run'
    ], 'An older same-platform pass still blocks a new native skip'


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
    assert [row['outcome'] for row in part['outcomes']] == ['not run', 'not run'], (
        'A part whose time is over starts no test and writes each one as not run'
    )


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


@pytest.mark.parametrize(('platform', 'count'), [('Linux', 20), ('macOS', 36)])
def test_cif_report_requires_the_last_planned_part(tmp_path, monkeypatch, capsys, platform, count):
    case = {'id': 'case', 'platform': platform, 'part': 'cif', 'applicable': True}
    outcome = {'id': case['id'], 'outcome': 'passed', 'duration': 1}
    part = {**case, 'part': f'cif 1/{count}', 'attempt': 1, 'outcomes': [outcome]}
    monkeypatch.setattr(run_report, 'gather', lambda _: ([case], [part]))
    monkeypatch.setattr(run_report, 'bind', lambda records, *_: (records, []))
    args = SimpleNamespace(outcomes=tmp_path, one_platform=True, previous='', save='', summary='')
    jobs = [
        {'name': f'CIF · {platform} · {number}/{count}', 'conclusion': 'success'}
        for number in range(1, count + 1)
    ]
    assert run_report.report_outcomes(args, jobs, jobs) == 0, (
        'The report accepts the complete CIF job list and its passing test outcome'
    )
    assert run_report.report_outcomes(args, jobs[:-1], jobs[:-1]) == 1, (
        'The report requires every planned CIF part even when the listed test has an outcome'
    )
    skipped = [*jobs[:-1], {**jobs[-1], 'conclusion': 'skipped'}]
    assert run_report.report_outcomes(args, skipped, skipped) == 1, (
        'The report refuses a skipped job on an active CIF route'
    )
    assert jobs[-1]['name'] in capsys.readouterr().out, 'The report names the missing CIF job'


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


# Job rows of a real run, as (attempt, name, conclusion). Attempts 1 to 3 were cancelled, attempt 4
# ran everything it planned. A matrix job cancelled or skipped before it starts keeps its
# unexpanded name.
COMPILE = 'compile · ${{ matrix.platform }}'
TEST = 'test · Linux · ${{ matrix.shard }}'
CIF = 'CIF · Linux · ${{ matrix.part }}/8'
RUN = [
    *[(1, name, 'cancelled') for name in ('changes', 'lint', 'build · Linux', COMPILE, TEST, CIF)],
    *[
        (2, name, 'success')
        for name in ('changes', 'lint', 'compile · Linux', 'compile · Windows')
    ],
    *[(2, name, 'cancelled') for name in ('build · Linux', TEST, CIF)],
    *[
        (3, name, 'success')
        for name in ('changes', 'lint', 'compile · Linux', 'compile · Windows')
    ],
    *[(3, name, 'cancelled') for name in ('build · Linux', TEST, CIF)],
    *[
        (4, name, 'success')
        for name in ('changes', 'lint', 'compile · Linux', 'compile · Windows')
    ],
    *[
        (4, name, 'success')
        for name in ('build · Linux', *(f'test · Linux · {k}/6' for k in range(1, 7)))
    ],
    (4, CIF, 'skipped'),
]


def reds_of(monkeypatch, rows, attempt):
    listed = [
        {'id': i, 'run_attempt': a, 'name': name, 'conclusion': conclusion}
        for i, (a, name, conclusion) in enumerate(rows)
    ]
    monkeypatch.setattr(run_report, 'every_job', lambda *_: listed)
    return run_report.report(run_report.jobs('o/r', '1', str(attempt), ''), set())[1]


def test_a_matrix_job_that_ran_again_replaces_its_cancelled_placeholder(monkeypatch):
    assert reds_of(monkeypatch, RUN, 4) == []


def test_a_matrix_job_cancelled_in_the_newest_attempt_stays_red(monkeypatch):
    names = ('build · Linux', TEST, CIF)
    assert reds_of(monkeypatch, RUN, 3) == [f'{name}: cancelled' for name in names]
    again = [*RUN, (5, TEST, 'cancelled')]
    assert reds_of(monkeypatch, again, 5) == [f'{TEST}: cancelled']


@pytest.mark.parametrize(
    ('job', 'conclusion'),
    [
        ('system · Linux · ${{ matrix.part }}/44', 'cancelled'),
        ('test · macOS · ${{ matrix.shard }}', 'cancelled'),
        ('docs', 'failure'),
        # A name without a title of its own could be any job's, so nothing replaces it.
        ('${{ matrix.name }}', 'cancelled'),
    ],
)
def test_a_red_job_that_did_not_run_again_stays_red(monkeypatch, job, conclusion):
    assert reds_of(monkeypatch, [*RUN, (3, job, conclusion)], 4) == [f'{job}: {conclusion}']


def test_a_red_part_of_a_matrix_job_that_ran_again_is_red(monkeypatch):
    rows = [(a, n, 'failure' if n.endswith('3/6') else c) for a, n, c in RUN]
    assert reds_of(monkeypatch, rows, 4) == ['test · Linux · 3/6: failure']


# Rows of a real run whose test part 6/6 alone ran again: attempt 2 lists the seven other jobs once
# more, with their runners and times of attempt 1. (attempt, id, name, conclusion, runner, started,
# completed, created), the times in December 2026.
COPIED = [
    (
        1,
        159774805416,
        'build · Linux',
        'success',
        1000097883,
        '24T23:30:38',
        '25T00:19:07',
        '24T23:30:35',
    ),
    (
        1,
        159795395451,
        'test · Linux · 1/6',
        'success',
        1000098025,
        '25T00:19:10',
        '25T00:31:02',
        '25T00:19:07',
    ),
    (
        1,
        159795395463,
        'test · Linux · 2/6',
        'success',
        1000098024,
        '25T00:19:10',
        '25T00:31:12',
        '25T00:19:07',
    ),
    (
        1,
        159795395459,
        'test · Linux · 3/6',
        'success',
        1000098021,
        '25T00:19:10',
        '25T00:29:02',
        '25T00:19:07',
    ),
    (
        1,
        159795395482,
        'test · Linux · 4/6',
        'success',
        1000098022,
        '25T00:19:10',
        '25T00:30:09',
        '25T00:19:07',
    ),
    (
        1,
        159795395377,
        'test · Linux · 5/6',
        'success',
        1000098020,
        '25T00:19:10',
        '25T00:31:07',
        '25T00:19:07',
    ),
    (
        1,
        159795395480,
        'test · Linux · 6/6',
        'failure',
        1000098023,
        '25T00:19:10',
        '25T00:32:43',
        '25T00:19:07',
    ),
    (
        1,
        159801505899,
        'Report',
        'failure',
        1000098058,
        '25T00:33:20',
        '25T00:33:30',
        '25T00:33:18',
    ),
    (
        2,
        159801944904,
        'build · Linux',
        'success',
        1000097883,
        '24T23:30:38',
        '25T00:19:07',
        '25T00:34:20',
    ),
    (
        2,
        159801946823,
        'test · Linux · 1/6',
        'success',
        1000098025,
        '25T00:19:10',
        '25T00:31:02',
        '25T00:34:20',
    ),
    (
        2,
        159801947784,
        'test · Linux · 2/6',
        'success',
        1000098024,
        '25T00:19:10',
        '25T00:31:12',
        '25T00:34:20',
    ),
    (
        2,
        159801948532,
        'test · Linux · 3/6',
        'success',
        1000098021,
        '25T00:19:10',
        '25T00:29:02',
        '25T00:34:20',
    ),
    (
        2,
        159801947512,
        'test · Linux · 4/6',
        'success',
        1000098022,
        '25T00:19:10',
        '25T00:30:09',
        '25T00:34:20',
    ),
    (
        2,
        159801948581,
        'test · Linux · 5/6',
        'success',
        1000098020,
        '25T00:19:10',
        '25T00:31:07',
        '25T00:34:20',
    ),
    (
        2,
        159801946167,
        'test · Linux · 6/6',
        'success',
        1000098059,
        '25T00:34:23',
        '25T00:45:16',
        '25T00:34:20',
    ),
    (
        2,
        159806748863,
        'Report',
        'failure',
        1000098103,
        '25T00:50:21',
        '25T00:50:41',
        '25T00:45:28',
    ),
]


def copied_run():
    names = ('run_attempt', 'id', 'name', 'conclusion', 'runner_id')
    times = ('started_at', 'completed_at', 'created_at')
    rows = []
    for row in COPIED:
        job = dict(zip(names, row[:5], strict=True))
        job |= {key: f'2026-12-{at}Z' for key, at in zip(times, row[5:], strict=True)}
        rows.append({**job, 'runner_name': f'GitHub Actions {row[4]}'})
    return rows


def part_of(job):
    """The record that execution kept, written a second before it ended."""
    ended = job['completed_at']
    return {
        'platform': 'Linux',
        'part': job['name'].removeprefix('test · Linux · '),
        'attempt': job['run_attempt'],
        'runner': job['runner_name'],
        'written': ended[:-3] + f'{int(ended[-3:-1]) - 1:02}Z',
    }


def ran_in(rows, attempt):
    return [r for r in rows if r['name'].startswith('test') and r['run_attempt'] == attempt]


def test_jobs_copied_into_a_new_attempt_keep_their_records(monkeypatch, tmp_path):
    rows = copied_run()
    monkeypatch.setattr(run_report, 'every_job', lambda *_: rows)
    latest = run_report.jobs('o/r', '1', '2', '')
    assert {r['name']: r['run_attempt'] for r in latest} == {
        'build · Linux': 1,
        **{f'test · Linux · {k}/6': 1 for k in range(1, 6)},
        'test · Linux · 6/6': 2,
        'Report': 2,
    }
    again = next(r for r in ran_in(rows, 2) if r['name'].endswith('6/6'))
    parts = [part_of(r) for r in [*ran_in(rows, 1), again]]
    kept, problems = run_report.bind(parts, rows, latest)
    assert problems == []
    # Part 6/6 counts by its second run alone.
    assert sorted((p['part'], p['attempt']) for p in kept) == [
        *((f'{k}/6', 1) for k in range(1, 6)),
        ('6/6', 2),
    ]
    listed = tmp_path / 'tests-linux-1'
    listed.mkdir()
    (listed / 'Linux.jsonl').write_text('', encoding='utf-8')
    assert run_report.lists_problems(tmp_path, latest) == []


@pytest.mark.parametrize(
    'change',
    [
        {'runner_id': 7, 'runner_name': 'GitHub Actions 7'},
        {'started_at': '2026-12-25T00:35:00Z', 'completed_at': '2026-12-25T00:40:00Z'},
    ],
)
def test_a_job_that_ran_again_is_no_copy(monkeypatch, change):
    rows = copied_run()
    first = next(r for r in ran_in(rows, 1) if r['name'].endswith('1/6'))
    second = next(r for r in ran_in(rows, 2) if r['name'].endswith('1/6'))
    second.update(change)
    monkeypatch.setattr(run_report, 'every_job', lambda *_: rows)
    latest = run_report.jobs('o/r', '1', '2', '')
    assert second in latest
    kept, problems = run_report.bind([part_of(first)], rows, latest)
    assert kept == []
    assert len(problems) == 1
    assert 'its latest execution kept no outcomes' in problems[0]


def test_explicit_qt_pieces_are_spread_across_parts(tmp_path, monkeypatch):
    case = tmp_path / 'tst_saves.qml'
    monkeypatch.setattr(qt_tier.ci_shard, 'table', lambda: {'qt_file_pieces': {case.name: 4}})
    parts = qt_tier.split([case], {case.name: 48}, 3, start=[0, 100, 200])
    assert sorted(map(len, parts)) == [1, 1, 2], (
        'An explicitly split file uses every part before it doubles up on one'
    )
    assert sorted(piece for part in parts for _, piece, _ in part) == list(range(4)), (
        'Spreading the file still assigns every piece exactly once'
    )

    night = qt_tier.split([case], {case.name: 48}, 4, start=[0, float('inf'), 100, 200])
    assert not night[1] and sorted(map(len, night)) == [0, 1, 1, 2], (
        'Night spreads a forced file across eligible parts and leaves the dedicated part empty'
    )
    assert sorted(piece for part in night for _, piece, _ in part) == list(range(4)), (
        'The dedicated part does not lose or duplicate a forced Qt piece'
    )


@pytest.mark.parametrize(
    ('file_limit', 'qt_timeout', 'limit'),
    [(None, '', None), (30, '240000', 30), (None, '240000', 240)],
)
def test_a_split_qt_data_row_gets_its_own_list_entry_and_outcome(
    tmp_path, monkeypatch, file_limit, qt_timeout, limit
):
    case = tmp_path / 'tests/unit/app/tst_tabs.qml'
    roster = tmp_path / 'rows.json'
    roster.write_text('{"test_rows": ["first:part", "second"]}', encoding='utf-8')
    monkeypatch.setattr(qt_tier, 'ROOT', tmp_path)
    table = {'qt_data_rows': {case.name: roster.name}}
    if file_limit:
        table['qt_function_limits'] = {case.name: {'limit': file_limit, 'functions': 1}}
    monkeypatch.setattr(qt_tier.ci_shard, 'table', lambda: table)
    monkeypatch.setattr(qt_tier, 'functions', lambda _runner, _case: ['Tabs::test_rows'])
    monkeypatch.setenv('EDI_OUTCOME_PLATFORM', 'Linux')
    monkeypatch.delenv('EDI_JOB_DEADLINE', raising=False)
    monkeypatch.setenv('QTEST_FUNCTION_TIMEOUT', qt_timeout)
    prefix = 'tests/unit/app/tst_tabs.qml::Tabs::test_rows'
    assert qt_tier.listing('runner', [case]) == [
        (prefix + ':first:part', True),
        (prefix + ':second', True),
    ], 'The manifest names both separately scheduled data rows'

    def answer(command, **options):
        assert options['timeout'] == limit, 'A selected row keeps the existing timeout policy'
        # The second invocation reporting a different, green row must stay red.
        (selected,) = command[7:]
        assert selected in {'Tabs::test_rows:first:part', 'Tabs::test_rows:second'}, (
            'Each runner invocation selects one listed row'
        )
        Path(command[4].removesuffix(',txt')).write_text(
            'PASS   : edi_app::Tabs::test_rows(first:part)\nTotals: all passed\n', encoding='utf-8'
        )
        return subprocess.CompletedProcess(command, 0)

    monkeypatch.setattr(qt_tier.subprocess, 'run', answer)
    target = outcomes.Writer(tmp_path, 'qt 1/1')
    assert qt_tier.run('runner', (case, 0, 1), target, {}) == (2, False), (
        'A different passing row leaves this part red'
    )
    rows = outcomes.read(tmp_path / 'qt-1-1.jsonl')['outcomes']
    assert [(row['id'], row['outcome']) for row in rows] == [
        (prefix + ':first:part', 'passed'),
        (prefix + ':second', 'failed'),
    ], 'The recorded results retain the two exact scheduled row identities'


def test_a_split_qt_file_applies_the_qt_deadline_and_continues(tmp_path, monkeypatch):
    case = tmp_path / 'tests/unit/app/tst_saves.qml'
    monkeypatch.setattr(qt_tier, 'ROOT', tmp_path)
    monkeypatch.setattr(qt_tier.ci_shard, 'table', lambda: {'qt_file_pieces': {case.name: 2}})
    names = ['Saves::test_first', 'Saves::test_second']
    monkeypatch.setattr(qt_tier, 'functions', lambda _runner, _case: names)
    monkeypatch.setenv('EDI_OUTCOME_PLATFORM', 'macOS')
    monkeypatch.setenv('QTEST_FUNCTION_TIMEOUT', '240000')
    monkeypatch.delenv('EDI_JOB_DEADLINE', raising=False)
    ran = []

    def answer(command, **options):
        (selected,) = command[7:]
        ran.append(selected)
        assert options['timeout'] == 240, 'The outer process enforces the configured Qt deadline'
        if selected == names[0]:
            raise subprocess.TimeoutExpired(command, options['timeout'])
        Path(command[4].removesuffix(',txt')).write_text(
            f'PASS   : edi_app::{selected}()\nTotals: all passed\n', encoding='utf-8'
        )
        return subprocess.CompletedProcess(command, 0)

    monkeypatch.setattr(qt_tier.subprocess, 'run', answer)
    target = outcomes.Writer(tmp_path, 'qt 1/1')
    assert qt_tier.run('runner', (case, 0, 1), target, {}) == (3, False), (
        'The timed-out selector and missing totals both count, and the next selector still runs'
    )
    rows = outcomes.read(tmp_path / 'qt-1-1.jsonl')['outcomes']
    prefix = 'tests/unit/app/tst_saves.qml::'
    assert ran == names and [(row['id'], row['outcome']) for row in rows] == [
        (prefix + 'Saves::test_first', 'failed'),
        (prefix + 'tst_saves::totals', 'failed'),
        (prefix + 'Saves::test_second', 'passed'),
    ], 'Every independent process runs even when a previous selector reaches its own deadline'
    assert '240 s limit' in rows[0]['message'], 'The timed-out outcome names its selector deadline'


@pytest.mark.parametrize(
    ('rows', 'ends', 'left', 'expected'),
    [
        ([(1, 'one'), (2.5, 'two')], 3.5, None, (0, False)),
        ([(1, 'one'), (2, 'one'), (2.5, '')], 6, None, (None, False)),
        ([(1, 'one'), (2, 'two')], 6, 2.5, (None, True)),
    ],
)
def test_an_aggregate_qt_deadline_follows_completed_data_rows(
    tmp_path, monkeypatch, rows, ends, left, expected
):
    log = tmp_path / 'report.txt'
    clock = 0.0
    schedule = iter(rows)
    next_row = next(schedule, None)

    class Process:
        returncode = None

        def __enter__(self):
            return self

        def __exit__(self, *_exc):
            return False

        def poll(self):
            return self.returncode

        def wait(self, *, timeout):
            nonlocal clock, next_row
            clock += timeout
            while next_row and next_row[0] <= clock:
                row = next_row[1]
                with log.open('a', encoding='utf-8') as report:
                    if row:
                        report.write(f'PASS   : edi_app::Tabs::test_rows({row})\n')
                    else:
                        report.write('QINFO  : edi_app::Tabs::test_rows(two) still busy\n')
                next_row = next(schedule, None)
            if clock < ends:
                raise subprocess.TimeoutExpired('runner', timeout)
            self.returncode = 0
            return self.returncode

        def kill(self):
            self.returncode = -9

    def start_process(command, *, env, start_new_session):
        assert env == {'CASE': 'its own'}, 'The case runs in the environment it was given'
        assert command == ['runner'] and start_new_session is False, (
            'The synthetic aggregate uses the unchanged command without a new session'
        )
        return Process()

    monkeypatch.setattr(qt_tier.time, 'monotonic', lambda: clock)
    monkeypatch.setattr(qt_tier.subprocess, 'Popen', start_process)
    result = qt_tier.execute_with_row_progress(
        ['runner'], log, 'Tabs::test_rows', 2, left, {'CASE': 'its own'}
    )
    assert result == expected, (
        'Distinct completed data rows buy their own interval, chatter cannot extend it, '
        'and the job deadline always wins'
    )


def test_qt_uses_long_allowances_only_for_named_functions(tmp_path, monkeypatch):
    case = tmp_path / 'tst_navigation.qml'
    monkeypatch.setattr(
        qt_tier, 'limits', lambda: {case.name: {'limit': 30, 'long_functions': {'test_walk': 240}}}
    )
    ordinary = qt_tier.invocation_limit(case, separately=True, selector='Test::test_step')
    long_function = qt_tier.invocation_limit(case, separately=True, selector='Test::test_walk')
    long_row = qt_tier.invocation_limit(case, separately=True, selector='Test::test_walk:last')
    assert (ordinary, long_function, long_row) == (30, 240, 240), (
        'Whole walks retain their measured allowance by function or tag and ordinary rows '
        'keep their deadline'
    )


def test_a_crash_costs_only_the_function_it_came_in(tmp_path, monkeypatch):
    case = tmp_path / 'tests/unit/app/tst_tabs.qml'
    monkeypatch.setattr(qt_tier, 'ROOT', tmp_path)
    monkeypatch.setattr(qt_tier, 'limits', dict)
    monkeypatch.setenv('EDI_OUTCOME_PLATFORM', 'Linux')
    names = ['Tabs::test_a', 'Tabs::test_b', 'Tabs::test_c', 'Tabs::test_d']
    monkeypatch.setattr(qt_tier, 'functions', lambda _runner, _case: names)
    ran = []

    def answer(command, **_options):
        batch = command[7:] or names
        ran.append(batch)
        lines = [f'PASS   : edi_app::{name}()' for name in batch]
        if 'Tabs::test_c' in batch:  # the program ends in it, so the report has no last line
            lines = lines[: batch.index('Tabs::test_c')]
        else:
            lines.append('Totals: all passed')
        Path(command[4].removesuffix(',txt')).write_text('\n'.join(lines) + '\n', encoding='utf-8')
        return subprocess.CompletedProcess(command, 139 if 'Tabs::test_c' in batch else 0)

    monkeypatch.setattr(qt_tier.subprocess, 'run', answer)
    target = outcomes.Writer(tmp_path, 'qt 1/1')
    assert qt_tier.run('runner', (case, 0, 1), target, {}) == (5, False), (
        'A crash records missing totals and leaves every function of the file with an outcome'
    )
    rows = outcomes.read(tmp_path / 'qt-1-1.jsonl')['outcomes']
    assert {row['id'].rpartition('::')[2]: row['outcome'] for row in rows} == {
        'test_a': 'passed',
        'test_b': 'passed',
        'test_c': 'failed',
        'test_d': 'passed',
        'totals': 'failed',
    }, 'The function in which the program ends and the missing totals are each red'
    assert max(ran.count(batch) for batch in ran) == 1, 'No batch may run twice after a crash'


def test_the_stack_of_a_crashed_program_is_kept_with_its_test(pytester, monkeypatch):
    pytester.makepyfile("""
        import os, pathlib
        def crash(number):
            folder = pathlib.Path(os.environ['EDI_CRASH_STACKS'])
            frames = ''.join(f'#{i} lib{number}.so+0x1 inner{i}\\n' for i in range(300))
            (folder / f'crash-{number}.txt').write_text(f'Received signal 11\\n{frames}')
        def test_crash():
            crash(1)
            assert False, 'the program died'
        def test_expected_crash(): crash(2)
        def test_later(): assert False, 'its own failure'
    """)
    monkeypatch.setenv('EDI_OUTCOMES', str(pytester.path / 'out'))
    monkeypatch.setenv('EDI_OUTCOME_PART', 'core')
    monkeypatch.setenv('EDI_CRASH_STACKS', '')
    result = pytester.runpytest_inprocess('-p', 'tools.ci.outcomes')
    rows = outcomes.read(pytester.path / 'out/core.jsonl')['outcomes']
    said = {row['id'].rpartition('::')[2]: row.get('message', '') for row in rows}
    assert 'the program died' in said['test_crash'], 'The failure itself stays in the outcome'
    assert 'Received signal 11\n#0 lib1.so+0x1 inner0' in said['test_crash'], 'So does the stack'
    assert 'inner299' not in said['test_crash'], 'A deep stack is cut at its outermost frames'
    assert 'lib2' not in said['test_later'], 'A crash stays with the test it came in'
    assert '#0 lib1.so+0x1 inner0' in result.stdout.str(), 'The log has the stack too'


def test_the_names_of_a_stack_replace_its_addresses_once_they_are_complete(tmp_path):
    bare = '\nReceived signal 11\n#0 lib.so+0x1\n#1 lib.so+0x2\nNamed:\n#0 lib.so+0x1 draw()\n'
    (tmp_path / 'crash-1.txt').write_text(bare, encoding='utf-8')
    assert outcomes.crash_stacks(tmp_path).splitlines() == bare.split('\n')[1:-1], (
        'A stack that was cut keeps its addresses'
    )
    whole = f'{bare}#1 lib.so+0x2 show()\nEnd of the stack\n'
    (tmp_path / 'crash-2.txt').write_text(whole, encoding='utf-8')
    assert outcomes.crash_stacks(tmp_path).splitlines() == [
        'Received signal 11',
        '#0 lib.so+0x1 draw()',
        '#1 lib.so+0x2 show()',
        'End of the stack',
    ]


@pytest.mark.parametrize(
    'text', ['', 'Received signal 6\n', 'Received signal 6\nNamed:\nEnd of the stack\n']
)
def test_a_stack_without_a_frame_is_kept(tmp_path, text):
    (tmp_path / 'crash-1.txt').write_text(text, encoding='utf-8')
    kept = outcomes.crash_stacks(tmp_path)
    assert kept == text.replace('Named:\n', '').rstrip('\n'), 'No frame is no reason to stop'
    assert not list(tmp_path.iterdir()), 'The next test does not read it again'


def test_the_qt_tier_keeps_the_stack_of_a_crash(tmp_path, monkeypatch):
    case = tmp_path / 'tests/unit/app/tst_tabs.qml'
    monkeypatch.setattr(qt_tier, 'limits', dict)

    def crash(command, **options):
        stack = Path(options['env']['EDI_CRASH_STACKS']) / 'crash-7.txt'
        stack.write_text('Received signal 11\n#0 libQt6Gui.so.6+0x1 draw()\n', encoding='utf-8')
        return subprocess.CompletedProcess(command, -11)

    monkeypatch.setattr(qt_tier.subprocess, 'run', crash)
    done, _, crashed = qt_tier.execute('runner', case, ['Tabs::test_a'], None)
    assert crashed, 'A run that a signal ended is a crash'
    assert '#0 libQt6Gui.so.6+0x1 draw()' in done['tst_tabs::totals'][1], (
        'Its outcome has the stack'
    )


@pytest.mark.parametrize('names', [['Fit::test_long'], ['Fit::test_long', 'Fit::test_short']])
@pytest.mark.parametrize('end', ['PASS  ', 'FAIL! '])
def test_the_recorded_times_of_a_file_add_up_to_the_time_of_its_program(
    tmp_path, monkeypatch, names, end
):
    case, clock = tmp_path / 'tests/unit/app/tst_fit.qml', [0.0]
    monkeypatch.setattr(qt_tier, 'ROOT', tmp_path)
    monkeypatch.setattr(qt_tier.ci_shard, 'table', dict)
    monkeypatch.setattr(qt_tier, 'functions', lambda _runner, _case: names)
    monkeypatch.setattr(qt_tier.time, 'monotonic', lambda: clock[0])
    monkeypatch.delenv('EDI_JOB_DEADLINE', raising=False)

    def starts_slowly(command, **_options):
        clock[0] += 200 + 660  # a long start, then a long function
        rows = [('PASS  ', 'Fit::initTestCase'), *(('PASS  ', name) for name in names)]
        rows.append((end, 'Fit::cleanupTestCase'))
        Path(command[4].removesuffix(',txt')).write_text(
            ''.join(f'{kind} : edi_app::{name}()\n' for kind, name in rows)
            + 'Totals: 3 passed, 0 failed, 0 skipped, 0 blacklisted, 860000ms\n',
            encoding='utf-8',
        )
        return subprocess.CompletedProcess(command, 0)

    monkeypatch.setattr(qt_tier.subprocess, 'run', starts_slowly)
    qt_tier.run('runner', (case, 0, 1), outcomes.Writer(tmp_path, 'qt 1/1'), {})
    rows = outcomes.read(tmp_path / 'qt-1-1.jsonl')['outcomes']
    assert len(rows) == len(names) + (end == 'FAIL! '), "Qt's own end is written only as a failure"
    assert sum(row['duration'] for row in rows) == pytest.approx(860, abs=0.01), (
        "No part of the program's time is lost, or its file is planned too short"
    )


def test_passing_qt_functions_leave_the_part_red_without_closing_totals(tmp_path, monkeypatch):
    case = tmp_path / 'tests/unit/app/tst_window.qml'
    names = ['Window::test_first', 'Window::test_last']
    monkeypatch.setattr(qt_tier, 'ROOT', tmp_path)
    monkeypatch.setattr(qt_tier.ci_shard, 'table', dict)
    monkeypatch.setattr(qt_tier, 'functions', lambda _runner, _case: names)
    monkeypatch.delenv('EDI_JOB_DEADLINE', raising=False)

    def exits_without_totals(command, **_options):
        Path(command[4].removesuffix(',txt')).write_text(
            ''.join(f'PASS   : edi_app::{name}()\n' for name in names), encoding='utf-8'
        )
        return subprocess.CompletedProcess(command, 0)

    monkeypatch.setattr(qt_tier.subprocess, 'run', exits_without_totals)
    target = outcomes.Writer(tmp_path, 'qt 1/1')
    assert qt_tier.run('runner', (case, 0, 1), target, {}) == (3, False), (
        'Passing functions and a zero exit still require the closing totals'
    )
    rows = outcomes.read(tmp_path / 'qt-1-1.jsonl')['outcomes']
    prefix = 'tests/unit/app/tst_window.qml::'
    assert [(row['id'], row['outcome']) for row in rows] == [
        (prefix + names[0], 'passed'),
        (prefix + names[1], 'passed'),
        (prefix + 'tst_window::totals', 'failed'),
    ], 'Each function keeps its pass and the file gets one failed totals row'
    assert "without Qt's closing totals" in rows[-1]['message'], (
        'The failed file outcome says that Qt did not write its closing totals'
    )


@pytest.mark.parametrize(
    ('platform', 'limits'),
    [('Linux', [15, 15, 6, 10, 10, 10, 2]), ('macOS', [45, 45, 6, 45, 45, 10, 2])],
)
def test_a_named_setup_has_its_own_limit_and_the_others_keep_theirs(monkeypatch, platform, limits):
    long = 'tests/integration/app/test_e04_t1_runtime_escapes.py'
    projects = 'tests/integration/app/test_e04_t1_projects.py'
    chart = 'tests/integration/app/test_shared_pattern_chart.py'
    scan = 'tests/system/py/test_scan_app_execution.py'
    accidents = 'tests/system/py/test_scan_accident_paths.py'
    other = 'tests/integration/app/test_other.py'
    monkeypatch.delenv('EDI_SETUP_MINUTES', raising=False)
    monkeypatch.setenv('EDI_OUTCOME_PLATFORM', platform)
    monkeypatch.setattr(outcomes, 'SHORT_SETUP', {chart, 'listed.py'})
    found = [
        outcomes.setup_minutes(f'{path}::test_a')
        for path in (long, projects, chart, scan, accidents, other, 'listed.py')
    ]
    assert found == limits, 'Only the named set-ups may differ from the common limits'
    assert all(
        (ROOT / path).is_file() for path in outcomes.LONG_SETUP | outcomes.LONG_SETUP_MACOS
    ), 'Every named set-up must belong to a test file that exists'


def test_a_missing_input_fails_the_tests_that_need_it_and_no_other(tmp_path):
    (tmp_path / 'test_needs.py').write_text(
        'import pathlib, pytest\n'
        "BUNDLE = pathlib.Path('build/onboarding-capture')\n"
        'def test_reads():\n    (BUNDLE / "manifest.json").read_text()\n'
        'def test_skips():\n    pytest.skip(f"no {BUNDLE}")\n'
        'def test_other_skip():\n    pytest.skip("not on this platform")\n'
        'def test_other():\n    pass\n',
        encoding='utf-8',
    )
    environment = os.environ | {
        'EDI_NOT_PREPARED': ' build/onboarding-capture',
        'EDI_OUTCOMES': str(tmp_path / 'out'),
        'EDI_OUTCOME_PART': 'app 1/1',
        'PYTHONPATH': str(ROOT),
        'PYTEST_ADDOPTS': '-p tools.ci.outcomes',
    }
    subprocess.run(
        [sys.executable, '-m', 'pytest', '-q', '-p', 'no:cacheprovider', 'test_needs.py'],
        cwd=tmp_path,
        env=environment,
        check=False,
    )
    rows = outcomes.read(tmp_path / 'out/app-1-1.jsonl')['outcomes']
    found = {row['id'].rpartition('::')[2]: row for row in rows}
    assert {name: row['outcome'] for name, row in found.items()} == {
        'test_reads': 'failed',
        'test_skips': 'failed',
        'test_other_skip': 'skipped',
        'test_other': 'passed',
    }, 'Only the tests that need the missing input may fail, and none may skip for it'
    told = 'not prepared: the step that makes build/onboarding-capture failed'
    assert all(told in found[name]['message'] for name in ('test_reads', 'test_skips'))


@pytest.mark.parametrize(('left', 'status'), [(None, 0), (16, 0), (14, 1), (-1, 1)])
def test_a_step_after_the_uploads_needs_enough_time(monkeypatch, capsys, left, status):
    monkeypatch.delenv('EDI_JOB_DEADLINE', raising=False)
    if left is not None:
        monkeypatch.setenv('EDI_JOB_DEADLINE', str(int(time.time()) + left * 60))
    assert outcomes.main(['left', '15']) == status
    assert ('not run' in capsys.readouterr().out) == bool(status)


@pytest.mark.parametrize(('first', 'status'), [('false', 1), ('true', 0)])
def test_a_red_command_does_not_hold_back_the_next(tmp_path, first, status):
    done = subprocess.run(
        ['bash', str(ROOT / 'tools/ci/run-each.sh'), first, 'echo ran > later'],
        cwd=tmp_path,
        check=False,
    )
    assert done.returncode == status
    assert (tmp_path / 'later').is_file()


def test_a_test_job_without_a_record_is_named():
    """A part that ran nothing and kept nothing must not pass for one that had nothing to run."""
    times = {'started_at': '2026-12-25T00:10:00Z', 'completed_at': '2026-12-25T00:20:30Z'}
    steps = [{'name': "Keep every test's outcome", 'conclusion': 'success'}]

    def job(number, name, **more):
        row = {'id': number, 'name': name, 'conclusion': 'success', 'run_attempt': 1}
        return {**row, 'runner_name': f'GitHub Actions {number}', 'steps': steps, **times, **more}

    jobs = [
        job(1, 'test · Linux · 1/2'),
        job(2, 'selector · Linux', conclusion='failure'),
        job(3, 'test · Linux · 2/2'),
        job(4, 'system · macOS · ${{ matrix.part }}/24', conclusion='skipped'),
        job(5, 'docs', steps=[{'name': 'Build', 'conclusion': 'success'}]),
    ]
    record = {**part_of(jobs[0]), 'outcomes': []}
    named = [line.partition(':')[0] for line in run_report.silent_jobs([record], jobs, jobs)]
    assert named == ['selector · Linux', 'test · Linux · 2/2']


# Read by hand from the plans: the parts that only replay pages or run the CLI projects, and every
# part of a pull request without core tests.
SAYS_SO = [
    (('Linux', 'pr', 'true'), 6, [6]),
    (('Linux', 'pr', 'false'), 6, [1, 2, 3, 4, 5, 6]),
    (('Linux', 'push', 'true'), 34, []),
    (('Linux', 'night', 'true'), 110, [86, 87, 88]),
    (('macOS', 'platform', 'true'), 4, []),
    (('macOS', 'push', 'true'), 7, []),
    (('Windows', 'pr', 'true'), 2, []),
    (('Windows', 'night', 'true'), 2, []),
]


@pytest.mark.parametrize(('route', 'count', 'empty'), SAYS_SO)
def test_a_part_that_counts_no_test_says_so(tmp_path, monkeypatch, capsys, route, count, empty):
    platform, cadence, core = route
    monkeypatch.setenv('EDI_OUTCOMES', str(tmp_path))
    data = ci_shard.table()
    assert len(ci_shard.plan(data, platform, cadence)) == count
    for k in range(1, count + 1):
        assert ci_shard.main(['steps', platform, f'{k}/{count}', cadence, core]) == 0
    capsys.readouterr()
    records = [outcomes.read(path) for path in tmp_path.glob('*.jsonl')]
    assert sorted(r['part'] for r in records) == [f'plan {k}/{count}' for k in empty]
    assert all(r['outcomes'] == [] and r['plan'] == [] for r in records)
    # A job that names an empty part adds no problem and no test of its own.
    assert run_report.account([], run_report.with_not_run([], records)) == ([], [])


@pytest.mark.parametrize(
    ('mode', 'core', 'lessons', 'says'),
    [
        ('fast', 'false', 'false', True),
        # These routes have tests, so a list without any is a lost one.
        ('fast', 'true', 'false', False),
        ('fast', 'false', 'true', False),
        ('full', 'false', 'false', False),
    ],
)
def test_a_list_says_that_its_route_has_no_tests(tmp_path, mode, core, lessons, says):
    """The script's last part over an empty list, read as the run's report reads it."""
    script = (ROOT / 'tools/ci/list-tests.sh').read_text(encoding='utf-8')
    end = script[script.index('# A pull request that changes only the app') :]
    target = tmp_path / 'tests-Linux-1/Linux.jsonl'
    made = tmp_path / 'list.jsonl'
    made.touch()
    env = {'MODE': mode, 'FAST_CORE': core, 'FAST_LESSONS': lessons, 'APP_PLATFORM': 'Linux'}
    env |= {'EDI_TEST_LIST': str(made), 'target': str(target), 'PATH': os.environ['PATH']}
    subprocess.run(['bash', '-euo', 'pipefail', '-c', end], check=True, env=env)
    assert (run_report.torn(tmp_path) == []) is says
    assert run_report.gather(tmp_path) == ([], [])


# The jobs of ci.yml that start pytest and keep no outcomes: what they check is not a test of the
# lists. A job with tests of its own keeps their outcomes instead of a line here.
NO_OUTCOMES = {
    'lint': 'the offline checks of the release and installer scripts',
    'build-linux': "a pull request's few app checks, in the job that built the app",
    'build-macos': 'the same steps as build-linux, whose app checks run on Linux alone',
    'docs': 'the pages run the verification notebooks for their results; `notebooks` tests them',
}


def test_every_job_that_runs_tests_keeps_their_outcomes():
    root = Path(run_report.__file__).resolve().parents[2]
    text = (root / '.github/workflows/ci.yml').read_text(encoding='utf-8')
    tasks = tomllib.loads((root / 'pixi.toml').read_text(encoding='utf-8'))['tasks']

    def runs_pytest(name):
        task = tasks.get(name, '')
        command = task if isinstance(task, str) else task.get('cmd', '')
        command = command if isinstance(command, str) else ' '.join(command)
        script = re.search(r'tools/[\w/-]+\.sh', command)
        if script:
            command += (root / script[0]).read_text(encoding='utf-8')
        return '-m pytest' in command

    found = set()
    for name, job in yaml.safe_load(text)['jobs'].items():
        steps = job.get('steps', [])
        commands = '\n'.join(step.get('run', '') for step in steps)
        called = set(re.findall(r'pixi run (?:-e [\w-]+ |--[\w-]+ )*([\w-]+)', commands))
        if '-m pytest' not in commands and not any(map(runs_pytest, called)):
            continue
        if not any(step.get('name') == run_report.KEEPS for step in steps):
            found.add(name)
    assert found == set(NO_OUTCOMES)


# A part planned to run a, b and c: the test it was in when its time ended, and what it writes.
CUT_PARTS = {
    'at its first test': ('a', {'a': 'passed', 'b': 'not run', 'c': 'not run'}),
    'in the middle': ('b', {'a': 'passed', 'b': 'passed', 'c': 'not run'}),
    'after its last test': ('c', {'a': 'passed', 'b': 'passed', 'c': 'passed'}),
    'before it began': ('start', {'a': 'not run', 'b': 'not run', 'c': 'not run'}),
    'in a test that hangs': ('hang', {'a': 'passed', 'b': 'unfinished', 'c': 'not run'}),
    'not cut': ('', {'a': 'passed', 'b': 'passed', 'c': 'passed'}),
}


@pytest.mark.parametrize(('cut', 'written'), CUT_PARTS.values(), ids=CUT_PARTS)
def test_a_cut_python_part_writes_each_test_it_did_not_reach(pytester, monkeypatch, cut, written):
    # The time starts with pytest itself, so a slow start of the program takes none of it.
    pytester.makeconftest("""
        import os, time
        import tools.ci.outcomes as outcomes
        def pytest_configure():
            cut = os.environ['CUT']
            outcomes.GRACE = 0.01 if cut == 'hang' else 3
            if cut:
                seconds = -1 if cut == 'start' else 2
                os.environ['EDI_JOB_DEADLINE'] = str(time.time() + seconds)
    """)
    pytester.makepyfile("""
        import os, time
        def stay(name):
            cut = os.environ['CUT']
            if cut == name:
                time.sleep(max(float(os.environ['EDI_JOB_DEADLINE']) - time.time(), 0) + 0.3)
            if cut == 'hang' and name == 'b':
                time.sleep(60)
        def test_a(): stay('a')
        def test_b(): stay('b')
        def test_c(): stay('c')
    """)
    monkeypatch.setenv('PYTHONPATH', str(ROOT))
    monkeypatch.setenv('EDI_OUTCOME_PART', 'core 1/1')
    monkeypatch.setenv('EDI_OUTCOMES', str(pytester.path / 'out'))
    monkeypatch.delenv('EDI_JOB_DEADLINE', raising=False)
    monkeypatch.setenv('CUT', cut)
    done = pytester.runpytest_subprocess('-p', 'tools.ci.outcomes')
    part = outcomes.read(pytester.path / 'out/core-1-1.jsonl')
    found = {row['id'].rpartition('::test_')[2]: row for row in part['outcomes']}
    assert {name: row['outcome'] for name, row in found.items()} == written, (
        'The part itself writes every planned test it did not reach, and no other, as not run'
    )
    missed = [name for name, outcome in written.items() if outcome == 'not run']
    assert all('time limit' in found[name]['message'] for name in missed), (
        'The row of a test that was not reached says that the time ended'
    )
    printed = re.findall(r'not run: \S+::test_(\w)$', done.stdout.str(), re.MULTILINE)
    assert printed == missed, "The part's own log names the same tests"
    assert (done.ret == 0) == (not cut), 'A part that was cut is red, a whole one is green'


QT_CUTS = {
    'at its first test': ('one', {'one': 'unfinished', 'two': 'not run', 'three': 'not run'}),
    'in the middle': ('two', {'one': 'passed', 'two': 'unfinished', 'three': 'not run'}),
    'between two files': ('between', {'one': 'passed', 'two': 'passed', 'three': 'not run'}),
    'after its last test': ('end', {'one': 'passed', 'two': 'passed', 'three': 'passed'}),
    'not cut': ('', {'one': 'passed', 'two': 'passed', 'three': 'passed'}),
}


@pytest.mark.parametrize(('cut', 'written'), QT_CUTS.values(), ids=QT_CUTS)
def test_a_cut_qt_part_writes_each_function_it_did_not_reach(
    tmp_path, monkeypatch, capsys, cut, written
):
    files = [tmp_path / f'tests/unit/app/tst_{name}.qml' for name in ('tabs', 'window')]
    functions = {files[0]: ['T::one', 'T::two'], files[1]: ['W::three']}
    clock = {'left': 100.0}

    def execute(_runner, case, batch, _limit):
        done = {}
        for function in batch or functions[case]:
            if function.endswith(f'::{cut}'):
                clock['left'] = -1.0
                return done, True, False
            done[function] = ('passed', '', 0.1)
        if cut == ('between' if case == files[0] else 'end'):
            clock['left'] = -1.0
        return done, False, False

    monkeypatch.setattr(qt_tier, 'ROOT', tmp_path)
    monkeypatch.setattr(qt_tier, 'cases', lambda: files)
    monkeypatch.setattr(qt_tier, 'limits', dict)
    monkeypatch.setattr(qt_tier.ci_shard, 'table', dict)
    monkeypatch.setattr(qt_tier, 'part_units', lambda *_: [(case, 0, 1) for case in files])
    monkeypatch.setattr(qt_tier, 'planned', lambda _runner, unit: (functions[unit[0]], ''))
    monkeypatch.setattr(qt_tier, 'execute', execute)
    monkeypatch.setattr(qt_tier.outcomes, 'seconds_left', lambda: clock['left'])
    monkeypatch.setattr(qt_tier.known_reds, 'read', dict)
    monkeypatch.setenv('EDI_OUTCOMES', str(tmp_path / 'out'))
    monkeypatch.setattr(sys, 'argv', ['qt_tier.py', 'runner', '--part', '1/1'])
    status = qt_tier.main()
    (path,) = (tmp_path / 'out').iterdir()
    rows = {row['id'].rpartition('::')[2]: row for row in outcomes.read(path)['outcomes']}
    assert {name: row['outcome'] for name, row in rows.items()} == written, (
        'The function the cut came in is unfinished, and every later one of any file is not run'
    )
    missed = [name for name, outcome in written.items() if outcome == 'not run']
    printed = re.findall(r'^not run: \S+::(\w+)$', capsys.readouterr().out, re.MULTILINE)
    assert printed == missed, "The part's own log names the same functions"
    assert (status == 0) == (set(written.values()) == {'passed'}), (
        'A part is red when one of its functions has no result'
    )


def report_of(folder, monkeypatch, capsys, records):
    """Report's exit status, log, summary and saved rows for these records of three core tests."""
    names = [f'tests/a.py::{name}' for name in 'abc']
    (folder / 'tests-Linux-1').mkdir(parents=True)
    listed = [{'id': x, 'platform': 'Linux', 'part': 'core', 'applicable': True} for x in names]
    (folder / 'tests-Linux-1/Linux.jsonl').write_text(
        ''.join(json.dumps(row) + '\n' for row in listed), encoding='utf-8'
    )
    (folder / 'outcomes-Linux-test-1-1').mkdir()
    head = {'platform': 'Linux', 'part': 'core 1/1', 'attempt': 1}
    (folder / 'outcomes-Linux-test-1-1/core-1-1.jsonl').write_text(
        ''.join(json.dumps(row) + '\n' for row in [head, *records]), encoding='utf-8'
    )
    monkeypatch.setattr(run_report, 'bind', lambda parts, *_: (parts, []))
    summary, saved = folder / 'summary.md', folder / 'saved.json'
    args = SimpleNamespace(
        outcomes=folder, one_platform=True, previous='', save=str(saved), summary=str(summary)
    )
    status = run_report.report_outcomes(args, [], [])
    rows = json.loads(saved.read_text(encoding='utf-8'))
    return status, capsys.readouterr().out, summary.read_text(encoding='utf-8'), rows


@pytest.mark.parametrize('kept', [0, 1, 2, 3])
@pytest.mark.parametrize('form', ['written by the part', 'only planned', 'older, without a plan'])
def test_report_counts_and_names_the_tests_that_were_not_run(
    tmp_path, monkeypatch, capsys, kept, form
):
    names = [f'tests/a.py::{name}' for name in 'abc']
    records = [] if form.startswith('older') else [{'plan': names}]
    records += [
        {'id': test, 'outcome': 'passed', 'duration': 0.5, 'message': ''} for test in names[:kept]
    ]
    if form == 'written by the part':
        why = 'not run: the job reached its time limit before this test'
        records += [
            {'id': test, 'outcome': 'not run', 'duration': None, 'message': why}
            for test in names[kept:]
        ]
    status, log, summary, rows = report_of(tmp_path, monkeypatch, capsys, records)
    missed = names[kept:]
    assert status == (1 if missed else 0), 'Report is red for a test that was not run'
    assert sorted(row['id'] for row in rows if row['outcome'] == 'not run') == missed, (
        'Each missing test is saved once as not run, whichever way its part left it out'
    )
    table = [
        [cell.strip() for cell in line.strip('|').split('|')]
        for line in summary.splitlines()
        if line.startswith('|')
    ]
    header = table[0]
    held = {}
    for row in table[2:]:
        for column in ('Passed', 'Failed', 'Skipped', 'Not run'):
            held[column] = held.get(column, 0) + int(row[header.index(column)])
    assert held == {'Passed': kept, 'Failed': 0, 'Skipped': 0, 'Not run': len(missed)}, (
        'The summary counts the missing tests in a column of their own'
    )
    _, title, listed = summary.partition(f'### {len(missed)} tests not run')
    assert bool(title) == bool(missed), 'A whole run has no list of missing tests'
    assert re.findall(r'^ +- (\S+)$', listed, re.MULTILINE) == missed, (
        'The list under the table names each missing test once'
    )
    assert [test for test in names if f'Linux: {test}' in log] == missed, (
        "Report's log names the missing tests too"
    )


def test_no_linux_night_part_is_planned_over_fifteen_minutes_of_tests():
    data = ci_shard.table()
    parts = ci_shard.plan(data, 'Linux', 'night')
    apart = len(data['night_apart']['Linux'])
    long_cases = [part for part in parts if part.get('long_app_node')]
    assert (len(parts), apart, len(long_cases)) == (110, 23, 2), (
        'The night has 110 parts: 85 general, 23 for one kind of test and two long app cases'
    )
    # The plan gives each part an average share of the app's pytest files. Deal them as the run
    # does, which leaves the parts with a long unit without any.
    weights = app_test_shard.app_weights('Linux', 'night')
    starts, pinned = app_test_shard.part_starts(data, 'Linux', 'night')
    nodes = [node for node in weights if node not in {part.get('long_app_node') for part in parts}]
    dealt = app_test_shard.plan_files(nodes, weights, len(parts), starts, pinned)
    before = data['night_start']['Linux']
    late, over = {}, {}
    for number, (part, mine) in enumerate(zip(parts, dealt, strict=True), 1):
        if part.get('long_app_node'):
            continue
        took = part['seconds'] - part.get('app_share', 0)
        took += sum(
            seconds
            for node, seconds in weights.items()
            if (node in mine or node.partition('::')[0] in mine)
            and node.partition('::')[0] not in pinned
        )
        tests = took - before['part'] - (before['core'] if part['core_shard'] != 'none' else 0)
        if tests > 15 * 60:
            over[number] = round(tests / 60, 1)
        if took > 25 * 60:
            late[number] = round(took / 60, 1)
    assert not over, f'ADR-0147: these parts are planned over 15 minutes of tests: {over}'
    assert not late, f'These parts are planned past the 25 minutes at which tests stop: {late}'


def mac_part_times(runs, weights):
    """The seconds of each test of a Mac part, and of each project its tests open together."""
    both = {*app_test_shard.SAME_PROJECTS, *app_test_shard.SAME_PROJECTS.values()}
    alone, projects = {}, {}
    for node in runs:
        path, _, test = node.partition('::')
        if path in both:
            name = test.partition('[')[2] or test
            projects[name] = max(projects.get(name, 0), weights[node])
        else:
            alone[node] = weights[node]
    return alone, projects


def test_the_mac_platform_parts_are_planned_under_25_minutes_and_open_each_project_once():
    data = ci_shard.table()
    group = set(
        json.loads(GROUPS.read_text(encoding='utf-8'))['groups']['macos-platform']['paths']
    )
    weights = app_test_shard.app_weights('macOS', 'platform')
    nodes = [node for node in weights if '::' in node and node.partition('::')[0] in group]
    placed, opened, late = Counter(), Counter(), {}
    starts = [
        data['platform_set_up']['macOS'] + start
        for start in app_test_shard.part_starts(data, 'macOS', 'platform')[0]
    ]
    dealt = app_test_shard.plan_parts(nodes, data, 'macOS', 'platform')
    for number, (start, mine) in enumerate(zip(starts, dealt, strict=True), 1):
        runs = [node for node in nodes if node in mine or node.partition('::')[0] in mine]
        alone, projects = mac_part_times(runs, weights)
        placed.update(runs)
        opened.update(projects.keys())
        minutes = (start + sum(alone.values()) + sum(projects.values())) / 60
        if minutes > 25:
            late[number] = round(minutes, 1)
    assert placed == Counter(nodes), 'Each app test of the macOS group runs in exactly one part'
    assert len(opened) > 80, 'The two files that open every project are among those tests'
    twice = [name for name, count in opened.items() if count > 1]
    assert not twice, f'All tests of a project run in one part, which opens it once: {twice}'
    assert not late, f'No CI job may take over 30 minutes; these parts are planned over 25: {late}'


def test_no_mac_platform_file_needs_the_onboarding_capture():
    # Before: each macOS part made the capture, eight minutes long. After: none of them does.
    group = json.loads(GROUPS.read_text(encoding='utf-8'))['groups']['macos-platform']['paths']
    readers = [
        path
        for path in group
        if re.search(
            r'onboarding-capture|ONBOARDING_CAPTURE', (ROOT / path).read_text(encoding='utf-8')
        )
    ]
    assert not readers, f'These files read the capture, which their part does not make: {readers}'


def test_the_two_lesson_parts_replay_each_lesson_once():
    sys.path.insert(0, str(ROOT / 'tools/docs'))
    import replay_plans  # noqa: PLC0415

    lessons = [f'lesson-{number}' for number in range(7)]
    count = ci_shard.table()['night_apart']['Linux'].count('replay_lessons')
    parts = [replay_plans.lesson_part(lessons, f'{k}/{count}') for k in range(1, count + 1)]
    assert count == 2, 'ADR-0147 gives the lesson results two parts'
    assert sorted(lesson for part in parts for lesson in part) == lessons, (
        'Each lesson is in exactly one part'
    )
    assert max(map(len, parts)) - min(map(len, parts)) <= 1, 'The parts are equally long'
    for wrong in ('0/2', '3/2', '2', 'a/2', ''):
        with pytest.raises(ValueError, match='is not K/N'):
            replay_plans.lesson_part(lessons, wrong)


@pytest.mark.parametrize(
    ('kept', 'reads', 'status'),
    [
        (None, 1, 0),
        ('same run, green', 0, 0),
        ('same run, not ended', 1, 0),
        ('another attempt', 1, 0),
        ('cut file', 1, 0),
        ('same run, red for good', 1, 1),
    ],
)
def test_report_reads_the_job_list_again_only_for_a_step_that_is_not_green(
    tmp_path, monkeypatch, capsys, kept, reads, status
):
    def found(result):
        steps = [{'name': 'Check the app', 'status': 'completed', 'conclusion': result}]
        return [{'name': 'test · Linux · 1/1', 'conclusion': 'success', 'steps': steps}]

    path = tmp_path / 'build/run-jobs.json'
    if kept:
        path.parent.mkdir()
        attempt = '1' if kept == 'another attempt' else '2'
        held = found({'same run, green': 'success', 'another attempt': 'success'}.get(kept, ''))
        text = json.dumps({'run': '7', 'attempt': attempt, 'jobs': held})
        path.write_text(text[:-9] if kept == 'cut file' else text, encoding='utf-8')
    asked = []

    def jobs(*_):
        asked.append(1)
        return found('failure' if kept == 'same run, red for good' else 'success')

    monkeypatch.setattr(run_report, 'jobs', jobs)
    for name, value in {
        'EDI_REPORT_JOBS': str(path),
        'GITHUB_REPOSITORY': 'enhantica/edi',
        'GITHUB_TOKEN': 'fixture-token',
        'GITHUB_RUN_ID': '7',
        'GITHUB_RUN_ATTEMPT': '2',
    }.items():
        monkeypatch.setenv(name, value)
    command = ['run_report.py', '--platform', 'Linux', '--ran', 'Check the app']
    monkeypatch.setattr(sys, 'argv', command)
    assert run_report.main() == status, 'A step is judged by what GitHub says of this attempt'
    assert len(asked) == reads, 'A green step of this attempt needs no second reading'
    if status == 0:
        assert run_report.main() == 0, 'The next step finds the list that was kept'
        assert len(asked) == reads, 'The list is read from GitHub once for all green steps'
    monkeypatch.setattr(sys, 'argv', [*command[:-1], 'A step that never ran'])
    assert run_report.main() == 1, 'A step in no job is red'
    assert 'ran green on no shard' in capsys.readouterr().out, 'and Report says why'


def test_every_part_of_the_demo_is_listed_and_recorded(tmp_path, monkeypatch):
    listed = tmp_path / 'list.jsonl'
    monkeypatch.setenv('EDI_OUTCOME_PLATFORM', 'Linux')
    assert outcomes.main(['demo-parts', str(listed)]) == 0
    tests = [json.loads(line)['id'] for line in listed.read_text(encoding='utf-8').splitlines()]
    assert tests == [f'app demo::part {part}' for part in (1, 2, 3)]
    monkeypatch.setenv('EDI_OUTCOMES', str(tmp_path / 'kept'))
    for part, status in (('1', 0), ('2', 3)):
        command = [sys.executable, '-c', f'raise SystemExit({status})']
        assert outcomes.main(['demo', part, '--', *command]) == status
    rows = [
        json.loads(line)
        for path in sorted((tmp_path / 'kept').rglob('*.jsonl'))
        for line in path.read_text(encoding='utf-8').splitlines()
    ]
    ended = {row['id']: row['outcome'] for row in rows if 'outcome' in row}
    assert ended == {'app demo::part 1': 'passed', 'app demo::part 2': 'failed'}
    with pytest.raises(SystemExit):
        outcomes.main(['demo', '4', '--', 'true'])
