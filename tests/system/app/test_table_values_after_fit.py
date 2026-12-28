"""The value a table draws after a fit, with the software renderer and with OpenGL."""

import json
import os
import re
import shlex
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
NATIVE_FILE = ROOT / 'tests/unit/app/tst_table_values_after_fit.qml'
CASES = ['fit-on-the-extra-tab', 'table-kept-open']


@pytest.fixture(scope='module', params=['software', 'opengl'])
def drawn_tables(request, tmp_path_factory):
    runner = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert runner.is_file(), 'The drawn tables need the app test runner'
    env = {
        key: value
        for key, value in os.environ.items()
        if key not in {'QT_QUICK_BACKEND', 'QT_QPA_PLATFORM'}
    }
    env |= {'EDI_CAPTURE_WIDTH': '1440', 'EDI_CAPTURE_HEIGHT': '960'}
    command = 'source tools/ci/app-platform.sh; app_capture_platform table-values || exit $?; '
    if request.param == 'software':
        # As on a computer whose graphics driver Qt Quick cannot use.
        env |= {'QT_QUICK_BACKEND': 'software', 'QT_QPA_PLATFORM': 'offscreen'}
    command += shlex.join([str(runner), '-input', str(NATIVE_FILE)])
    result = subprocess.run(
        ['bash', '-c', command],
        cwd=ROOT,
        env=env,
        capture_output=True,
        text=True,
        timeout=180,
        check=False,
    )
    output = result.stdout + result.stderr
    (tmp_path_factory.mktemp('tables') / f'{request.param}.log').write_text(output)
    return request.param, output


@pytest.mark.parametrize('case', CASES)
def test_table_draws_the_fitted_value(case, drawn_tables):
    renderer, output = drawn_tables
    assert re.search(r'Totals: \d+ passed, \d+ failed, 0 skipped', output), (
        'The app test runner finishes every case: ' + output[-4000:]
    )
    software = str(renderer == 'software').lower()
    assert output.count('drawn by the software renderer: ' + software) == len(CASES), (
        'Every case is drawn by the renderer it names'
    )
    marker = f'::TableValuesAfterFit::test_drawn_value({case})'
    rows = [
        line
        for line in output.splitlines()
        if marker in line and line.startswith(('PASS', 'FAIL', 'SKIP'))
    ]
    if len(rows) != 1 or not rows[0].startswith('PASS'):
        prefix = 'TABLE_CELL_FRAME '
        captures = [line.split(prefix, 1)[1] for line in output.splitlines() if prefix in line]
        captures = [capture for capture in captures if json.loads(capture)['tag'] == case]
        pytest.fail(
            '\n'.join(['The table draws the value the fit gave: ' + '\n'.join(rows), *captures])
        )
