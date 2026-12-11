"""ADR-0017 parameter notation across the app, report and notebook."""

import importlib
import json
import re
import shutil
from contextlib import suppress
from decimal import Decimal
from pathlib import Path

import edi
import pytest
from bs4 import BeautifulSoup

from tests.fixtures.parameter_notation.reference import (
    SU_VALUES,
    VALUES,
    expected_pair,
    expected_plain,
    parse,
)
from tests.system.py.test_tutorial_display_tables import document, named_table

ROOT = Path(__file__).resolve().parents[3]
HEADERS = [
    '#',
    'datablock',
    'category',
    'entry',
    'parameter',
    'value',
    's.u.',
    'min',
    'max',
    'units',
    'free',
]


@pytest.fixture(scope='module', autouse=True)
def notebook_runtime():
    # IPython's optional startup is shared by the module's notebook observations.
    with suppress(ImportError):
        importlib.import_module('IPython.display')


def project(tmp_path, value, su, rule):
    directory = tmp_path / 'project'
    shutil.copytree(ROOT / 'tests/fixtures/loop_parameter_ids/line-segment', directory)
    loaded = edi.Project.load(directory)
    loaded.su_rule = rule
    parameter = loaded.experiments['bank'].background[0].intensity
    parameter.value = value
    parameter.uncertainty = su
    parameter.start_value = value
    parameter.free = True
    return loaded, parameter


def cells(loaded, surface):
    if surface == 'model':
        rows = json.loads(loaded.report.model(excluded=['data', 'reflections']).to_json())[
            'parameters'
        ]
        row = next(row for row in rows if row['unique_name'] == 'bank.background.pA.intensity')
        return row['value_cell'], row.get('su_cell', ''), row.get('start_cell', '')
    if surface == 'notebook':
        loaded.report.html_offline = False
        soup = document(loaded.display.parameters.all())
    else:
        soup = BeautifulSoup(loaded.report.as_html(offline=False), 'html.parser')
        # A CWL report names the background coordinate by its physical axis.
        table = named_table(soup, ['2θ (deg)', 'intensity'])
        for row in table.select('tbody tr'):
            coordinate, token = [
                cell.get_text('', strip=True) for cell in row.find_all('td', recursive=False)
            ]
            if coordinate != '10.011':  # pA in the authored line-segment fixture
                continue
            match = re.fullmatch(r'([^()]+)\(([^()]+)\)(.*)', token)
            if not match:
                return token, '', None
            mantissa, power = parse(match[1] + match[3])
            error = match[2]
            error_value = Decimal(error)
            if not any(char in error.lower() for char in '.e'):
                error_value *= Decimal(1).scaleb(mantissa.as_tuple().exponent)
            suffix = '' if power is None else 'e' + str(power)
            return match[1] + match[3], str(error_value) + suffix, None
        raise AssertionError(
            'Parameter notation: HTML report contains the authored background point at 10.011°'
        )
    table = named_table(soup, HEADERS)
    for row in table.select('tbody tr'):
        columns = [cell.get_text('', strip=True) for cell in row.find_all('td', recursive=False)]
        if columns[1:5] == ['bank', 'background', 'pA', 'intensity']:
            return columns[5], columns[6], None
    raise AssertionError(
        'Parameter notation: the actual table must contain the authored background row'
    )


def check_plain(text, value):
    assert text == expected_plain(value), (
        'Parameter notation: the value keeps its display digits and uses decimals '
        'unless a power of ten is strictly shorter'
    )


@pytest.mark.parametrize('surface', ['model', 'report', 'notebook'])
@pytest.mark.parametrize('value', VALUES)
def test_plain_value_and_start_use_the_shorter_form(tmp_path, surface, value):
    loaded, parameter = project(tmp_path, value, 0.0, 'iucr_19')
    before = parameter.value.hex()
    shown, _su, start = cells(loaded, surface)
    check_plain(shown, value)
    if surface == 'model':
        check_plain(start, value)
    assert parameter.value.hex() == before, (
        'Parameter notation: rendering cannot replace the stored double '
        'with its displayed rounding'
    )


@pytest.mark.parametrize('surface', ['model', 'report', 'notebook'])
@pytest.mark.parametrize('rule', ['iucr_19', 'iucr_99'])
@pytest.mark.parametrize('value', SU_VALUES)
def test_value_and_su_keep_iucr_rounding_in_their_own_forms(tmp_path, surface, rule, value):
    su = 0.00000201 if abs(value) < 1 else 0.00201
    loaded, parameter = project(tmp_path, value, su, rule)
    before = parameter.value.hex(), parameter.uncertainty.hex()
    shown, uncertainty, _start = cells(loaded, surface)
    # Reports always use recommendation 12, including their shared notebook/model views.
    # The project rule still governs app fields and saved files.
    expected_value, expected_su = expected_pair(value, su, 'iucr_19')
    assert shown == expected_value, (
        'Parameter notation: the shorter form retains every digit implied by the rounded s.u.'
    )
    if surface == 'report':
        bracket, bracket_power = parse(uncertainty)
        expected_error, error_power = parse(expected_su)
        assert bracket.scaleb(bracket_power or 0) == expected_error.scaleb(error_power or 0), (
            'Parameter notation: the HTML report bracket denotes the rounded s.u. '
            'in units of the last digit of the value'
        )
    else:
        assert uncertainty == expected_su, (
            'Parameter notation: each separate s.u. cell chooses its own shorter form'
        )
    assert (parameter.value.hex(), parameter.uncertainty.hex()) == before, (
        'Parameter notation: display preserves both scientific input doubles bit for bit'
    )


@pytest.mark.parametrize('value', VALUES)
def test_actual_app_parameter_table_uses_the_shorter_form(value, app_observations):
    check_plain(app_observations['plain'][VALUES.index(value)], value)


@pytest.fixture(scope='module')
def app_observations():
    import os  # noqa: PLC0415 - native app-only observation
    import subprocess  # noqa: PLC0415

    runner = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    from tests.fixtures.native_ui_script.runner import require_runner  # noqa: PLC0415

    require_runner(runner)
    result = subprocess.run(
        [
            str(runner),
            '-input',
            str(ROOT / 'tests/fixtures/parameter_notation/observe.qml'),
            '-o',
            '-,txt',
        ],
        env={**os.environ, 'QT_QPA_PLATFORM': 'offscreen', 'QT_QUICK_BACKEND': 'software'},
        text=True,
        capture_output=True,
        check=False,
        timeout=120,
    )
    assert result.returncode == 0, (
        'Parameter notation: the real Qt observer reaches both project uncertainty rules: '
        + result.stdout
        + result.stderr
    )
    prefix = 'PARAMETER_NOTATION_PAIRS '
    lines = [line.split(prefix, 1)[1] for line in result.stdout.splitlines() if prefix in line]
    assert len(lines) == 1, (
        'Parameter notation: the native observer returns one complete pair matrix'
    )
    return json.loads(lines[0])


@pytest.mark.parametrize('rule', ['iucr_19', 'iucr_99'])
@pytest.mark.parametrize('value', SU_VALUES)
def test_actual_app_value_and_su_choose_their_forms_independently(value, rule, app_observations):
    row = next(
        item
        for item in app_observations['pairs']
        if item['value'] == value and item['rule'] == rule
    )
    su = 0.00000201 if abs(value) < 1 else 0.00201
    shown, error = expected_pair(value, su, rule)
    assert row['shown'] == shown, (
        'Parameter notation: the app shows the project IUCr rounded value in its shorter form'
    )
    assert row['error'] == error, (
        'Parameter notation: the actual app standard uncertainty chooses its own shorter form'
    )
