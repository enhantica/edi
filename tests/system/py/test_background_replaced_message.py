"""Messages name a fitted background an automatic estimate replaces, once (ADR-0040, point 5)."""

import os
import re
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
KINDS = ('line-segment', 'polynomial', 'chebyshev')
CASES = (
    'test_data_changed_outside',
    'test_nothing_changed_outside',
    *(f'test_fixed_again:{kind}' for kind in KINDS),
    'test_type_changes',
    'test_data_loaded_over_a_fit',
    'test_data_loaded_without_a_fit',
    *(f'test_reopened:{kind}' for kind in KINDS),
    *(f'test_written_by_26_21:{kind}' for kind in KINDS),
    'test_left_free_by_26_20',
    *(f'test_no_uncertainty:{kind}' for kind in KINDS),
)


@pytest.fixture(scope='module')
def output():
    """One run of the app's cases; each has a window and a project of its own."""
    runner = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert runner.is_file(), 'The messages are read from the production Qt test program'
    source = ROOT / 'tests/unit/app/tst_background_replaced.qml'
    result = subprocess.run(
        [str(runner), '-input', str(source), '-o', '-,txt'],
        capture_output=True,
        text=True,
        timeout=300,
        check=False,
        env={**os.environ, 'QT_QPA_PLATFORM': 'offscreen', 'QT_QUICK_BACKEND': 'software'},
    )
    assert 'Totals:' in result.stdout, (
        'The test program runs to its end: ' + result.stdout + result.stderr
    )
    return result.stdout


@pytest.mark.parametrize('selected', CASES)
def test_replaced_fitted_background_is_named_once(output, selected):
    function, _, tag = selected.partition(':')
    case = re.escape(f'edi_app::BackgroundReplaced::{function}({tag})')
    verdicts = re.findall(rf'^(\w+)!?\s*: {case}(.*(?:\n   .*)*)', output, re.MULTILINE)
    results = [(word, text) for word, text in verdicts if word in {'PASS', 'FAIL', 'SKIP'}]
    assert [word for word, _ in results] == ['PASS'], (
        f'A fitted background an estimate replaces is named once, and nothing else is: {results}'
    )
