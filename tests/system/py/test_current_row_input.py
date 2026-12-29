"""Every production table follows the owner's current-row input convention."""

import json
import os
import re
import signal
import subprocess
from collections import Counter
from pathlib import Path

import pytest

from tests.fixtures.native_process import environment_bash
from tests.integration.py.test_table_and_about_contract import (
    QML,
    properties,
    qml_objects,
    table_census,
)
from tests.system.app.test_report_and_parameter_views import CASES as APP_CASES

ROOT = Path(__file__).resolve().parents[3]
CATALOGUE = json.loads((ROOT / 'tests/fixtures/current_row_input/catalogue.json').read_text())
ADDITIONAL = json.loads((ROOT / 'tests/fixtures/current_row_input/additional.json').read_text())
APP_INPUT_CASES = {
    'Components/AtomTypeDialog.qml': (
        'tst_atom_type_popup_filter.qml',
        'AtomTypePopupFilter::test_atom_type_dialog_searches_isotopes',
    ),
}
CASES = [
    row['table'] + '-' + mode + '-' + theme
    for row in CATALOGUE
    for theme in ('light', 'dark')
    for mode in (
        ['passive']
        if row['passive']
        else ['readonly', 'keyboard', 'background', 'hover']
        + ['editable' + str(column) for column in row['editable']]
        + (['cursor'] if row['textColumn'] is not None else [])
    )
]
CASES += [
    'window.' + table + '-' + mode + '-' + theme
    for table in ('atomSites.list', 'parameters.list')
    for mode in ('selection', 'cursor', 'background')
    for theme in ('light', 'dark')
]
ADDITIONAL_CASES = {
    f'{row["table"]}-cells-{theme}'
    for row in ADDITIONAL
    if 'qtCase' not in row
    for theme in ('light', 'dark')
}
DIRECT_CASES = [row for row in ADDITIONAL if 'qtCase' in row]
CASES += sorted(ADDITIONAL_CASES)


def test_every_production_table_has_a_real_input_case():
    assert set(APP_INPUT_CASES.values()) <= set(APP_CASES), (
        'Each separately driven dialog table has an exact collected native input case'
    )
    live = Counter(path for path, _ in table_census())
    covered = Counter(row['path'] for row in CATALOGUE)
    covered.update(APP_INPUT_CASES.keys())
    covered.update(row['path'] for row in ADDITIONAL)
    assert len(CASES) == len(set(CASES)) and len(ADDITIONAL_CASES) == 2 * (
        len(ADDITIONAL) - len(DIRECT_CASES)
    ), 'Every production table, input path and theme has one distinct runtime witness'
    direct_ids = {row['qtCase'] for row in DIRECT_CASES}
    assert len(direct_ids) == len(DIRECT_CASES), 'Each direct click has a distinct Qt case'
    actor = (ROOT / 'tests/unit/app/tst_current_row_catalogue.qml').read_text()
    for row in DIRECT_CASES:
        entry = re.escape(row['qtCase'])
        table = re.escape(row['table'])
        assert re.search(rf'function {entry}\(\)\s*\{{\s*checkRowClick\("{table}"\);', actor), (
            'The independently collected Qt case must click the declared real table: '
            + row['table']
        )
    declarations = [(row['path'], row['source']) for row in ADDITIONAL]
    assert len(set(declarations)) == len(declarations), (
        'Each additional case identifies a distinct production table declaration'
    )
    for path, identity in declarations:
        matches = []
        for kind, body in qml_objects((QML / path).read_text()):
            values = dict(properties(body))
            if kind.rsplit('.', 1)[-1] in {'DataTable', 'ListView'} and 'delegate' in values:
                matches.append(values.get('id', values.get('objectName', '').strip('"')))
        assert matches.count(identity) == 1, (path, identity, matches)
    assert live == covered, (
        'The real-input inventory covers every production table, including both background forms. '
        f'Missing input cases: {dict(live - covered)}. Stale input cases: {dict(covered - live)}.'
    )


def input_suite(case):
    if case.startswith('window.'):
        return 'CurrentRowWindow', 'tst_current_row_window.qml'
    if case in ADDITIONAL_CASES:
        return 'CurrentRowCatalogue', 'tst_current_row_catalogue.qml'
    return 'CurrentRowInput', 'tst_current_row_input.qml'


def receipt(output, case):
    suite, _ = input_suite(case)
    identity = r'(?:edi_app::)?' + re.escape(suite + '::test_input(' + case + ')')
    passed = re.findall(r'^PASS\s*:\s*' + identity + r'\s*$', output, re.MULTILINE)
    failed = re.findall(r'^(?:FAIL!|SKIP|QFATAL)\s*:\s*' + identity, output, re.MULTILINE)
    return len(passed) == 1 and not failed


def test_input_receipt_refuses_missing_duplicate_and_failed_rows():
    case = CASES[0]
    line = 'PASS   : CurrentRowInput::test_input(' + case + ')\n'
    assert receipt(line, case), 'One completed real-input case is recognized'
    assert not receipt('', case), 'An unexecuted input path cannot count as a pass'
    assert not receipt(line * 2, case), 'Duplicate observations cannot impersonate one input path'
    assert not receipt(line + line.replace('PASS   ', 'FAIL!  '), case), (
        'A failed current-row input case cannot count as a passing receipt'
    )


@pytest.fixture(scope='module')
def input_output(request):
    runner = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    groups = {}
    for item in request.session.items:
        if item.module is request.module and hasattr(item, 'callspec'):
            case = item.callspec.params['case']
            groups.setdefault(input_batch(case), []).append(case)
    receipts = {}
    for (table, theme), cases in groups.items():
        suite, qml = input_suite(cases[0])
        process = subprocess.Popen(
            [
                environment_bash(),
                str(ROOT / 'tests/fixtures/scan_views/run.sh'),
                str(runner),
                '-input',
                str(ROOT / 'tests/unit/app' / qml),
                '-o',
                '-,txt',
                *[suite + '::test_input:' + case for case in cases],
            ],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            start_new_session=True,
        )
        print(f'Real-input actor {process.pid}: {table} {theme}'.rstrip(), flush=True)
        try:
            output, _ = process.communicate(timeout=60)
            code = process.returncode
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            output, _ = process.communicate()
            code = -999
        print(output, flush=True)
        for case in cases:
            receipts[case] = (code, output, suite)
    return receipts


@pytest.mark.parametrize('case', CASES)
def test_each_table_uses_one_current_row_for_real_input(input_output, case):
    code, output, suite = input_output[case]
    assert 0 <= code < 128 and suite + '::cleanupTestCase()' in output, (
        'The real table input actor must finish without a crash or watchdog expiry: ' + case
    )
    assert receipt(output, case), (
        'Real pointer and keyboard input must follow the current-row, marker and editing '
        'policy of each table: ' + case
    )


def input_batch(case):
    table = case.partition('-')[0]
    # The Scattering lengths fixture opens a saved project and waits for the real sidebar.
    # Run each theme within the existing per-process timeout.
    theme = case.rpartition('-')[2] if table == 'scatteringLengths.list' else ''
    return table, theme
