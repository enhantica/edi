"""The app shows data files of zero counts and refuses to fit or estimate from them."""

import os
import re
import subprocess
from pathlib import Path

import pytest

from tests.fixtures import zero_counts
from tests.integration.app.test_e04_t1_runtime_escapes import runner

ROOT = Path(__file__).resolve().parents[3]
SCANS = {'none': (), 'first': ('01.xy',), 'middle': ('02.xy',), 'every': zero_counts.FILES}
CASES = [
    *(f'test_scan_shows_every_file:{place}' for place in SCANS),
    'test_alone_is_shown_and_not_fitted',
    'test_background_is_not_estimated',
]


@pytest.fixture(scope='module')
def output(tmp_path_factory):
    """One run of the app's cases; each opens a project of its own."""
    root = tmp_path_factory.mktemp('beam-off')
    for place, zero in SCANS.items():
        zero_counts.scan(root / f'scan-{place}', zero)
    zero_counts.alone(root / 'alone')
    result = subprocess.run(
        [
            str(runner()),
            '-input',
            str(ROOT / 'tests/fixtures/zero_counts_app/tst_zero_counts.qml'),
            '-o',
            '-,txt',
        ],
        capture_output=True,
        text=True,
        timeout=120,
        check=False,
        env={
            **os.environ,
            'EDI_ACCEPTANCE_REFERENCE': str(root),
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
        },
    )
    assert 'Totals:' in result.stdout, (
        'The test program runs to its end: ' + result.stdout + result.stderr
    )
    return result.stdout


@pytest.mark.parametrize('selected', CASES)
def test_the_app_shows_zero_counts(output, selected):
    function, _, tag = selected.partition(':')
    case = re.escape(f'edi_app::ZeroCounts::{function}({tag})')
    verdicts = re.findall(rf'^(\w+)!?\s*: {case}(.*(?:\n   .*)*)', output, re.MULTILINE)
    results = [(word, text) for word, text in verdicts if word in {'PASS', 'FAIL', 'SKIP'}]
    assert [word for word, _ in results] == ['PASS'], (
        f'A file of zero counts is shown, and neither fitted nor estimated from: {results}'
    )
