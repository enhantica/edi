# SPDX-License-Identifier: BSD-3-Clause
"""The test list of a program with several suites, compared with what its full run reports."""

import os
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/ci'))

import outcomes  # noqa: E402

PROGRAMS = ROOT / 'build/app/app'
SUITES = {
    'edi_assistant_ui_tests --companion-suites': {
        'ConnectionServicesTests',
        'CopilotFollowUpTests',
    },
    'edi_online_search_tests': {'OnlineSearchPaging', 'OnlineSearchMore'},
    'edi_scan_save_tests': {'ScanSaveTests', 'SetAsideFolderTests'},
}
# Their full runs take seconds. The scan and save suites take minutes and have a step of their own.
SHORT = ['edi_assistant_ui_tests --companion-suites', 'edi_online_search_tests']


@pytest.fixture(autouse=True)
def offscreen(monkeypatch):
    monkeypatch.setenv('QT_QPA_PLATFORM', 'offscreen')


def listed(command: str) -> list[str]:
    program, *arguments = command.split()
    return outcomes.qt_listing(str(PROGRAMS / program), arguments, [])[0]


@pytest.mark.skipif(os.name == 'nt', reason='CI lists these programs on Linux and macOS')
@pytest.mark.parametrize('command', SUITES)
def test_the_list_names_every_suite_once(command):
    cases = listed(command)
    assert {case.partition('::')[0].rpartition(':')[2] for case in cases} == SUITES[command]
    assert len(cases) == len(set(cases)), 'No case is listed twice'


@pytest.mark.skipif(os.name == 'nt', reason='CI lists these programs on Linux and macOS')
@pytest.mark.parametrize('command', SHORT)
def test_a_full_run_reports_the_listed_cases(command, tmp_path, monkeypatch):
    monkeypatch.setenv('EDI_OUTCOMES', str(tmp_path))
    monkeypatch.setenv('EDI_OUTCOME_PART', 'suites')
    program, *arguments = command.split()
    binary = str(PROGRAMS / program)
    assert outcomes.main(['qt-list', binary, *arguments]) == 0, 'The list is written'
    outcomes.main(['qt-run', binary, *arguments])  # a red test is its own step's red
    record = outcomes.read(next(tmp_path.iterdir()))
    assert {row['id'] for row in record['outcomes']} == set(listed(command))
