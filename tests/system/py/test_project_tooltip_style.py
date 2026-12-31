"""Census actual app tooltip delegates, including live desktop and web popup branches."""

import json
import os
import re
import subprocess
from collections import Counter
from pathlib import Path

import pytest

from tests.fixtures.native_process import environment_bash

ROOT = Path(__file__).resolve().parents[3]
SCOPES = [
    'project',
    'structure',
    'experiment',
    'analysis',
    'report',
    'preparing',
    'save-native',
    'save-web-disk',
    'save-web-fallback',
    'web-open',
    'browser-warning',
]
CONTROLS = {
    'counterexamples': ('test_counterexamples()',),
    'shared_wrap_width': ('test_shared_wrap_width()',),
    'disabled_choice_class': ('test_disabled_choice_class()',),
    'balanced_placement': (
        'test_balanced_placement()',
        'test_open_tooltip_stays_above_when_text_grows()',
        'test_outdated_fit_tooltip_keeps_result_clickable()',
    ),
}
RECEIPTS_BY_SCOPE = {**CONTROLS, **{scope: (f'test_live_tree({scope})',) for scope in SCOPES}}
FUNCTIONS = {name.split('(')[0] for names in CONTROLS.values() for name in names} | {
    'test_live_tree'
}
LIFECYCLE = ('initTestCase()', 'cleanupTestCase()')
QML = ROOT / 'tests/unit/app/tst_tooltip_style.qml'
PLATFORM_RUNNER = ROOT / 'tests/fixtures/scan_views/run.sh'


@pytest.fixture(scope='module')
def tooltip_runner():
    binary = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert binary.is_file(), 'Tooltip census requires the actual app test host'
    inventory = subprocess.run(
        [environment_bash(), str(PLATFORM_RUNNER), str(binary), '-input', str(QML), '-functions'],
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )
    assert inventory.returncode == 0, (
        'Qt must enumerate the live tooltip checks: ' + inventory.stderr
    )
    output = inventory.stdout + inventory.stderr
    functions = re.findall(r'^ToolTipStyle::(test_\w+)\(\)$', output, re.MULTILINE)
    assert Counter(functions) == Counter(FUNCTIONS), (
        'Each native tooltip function must have an owner: ' + output
    )
    return binary


@pytest.mark.parametrize('scope', list(RECEIPTS_BY_SCOPE))
def test_every_live_tooltip_uses_the_app_delegate(scope, tooltip_runner):
    names = RECEIPTS_BY_SCOPE[scope]
    selectors = (
        [f'ToolTipStyle::{name.removesuffix("()")}' for name in names]
        if scope in CONTROLS
        else [f'ToolTipStyle::test_live_tree:{scope}']
    )
    run = subprocess.run(
        [
            environment_bash(),
            str(PLATFORM_RUNNER),
            str(tooltip_runner),
            '-input',
            str(QML),
            '-o',
            '-,txt',
            *selectors,
        ],
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )
    output = run.stdout + run.stderr
    totals = re.findall(
        r'Totals:\s+(\d+) passed, (\d+) failed, (\d+) skipped, (\d+) blacklisted', output
    )
    assert len(totals) == 1, (
        'The complete live-tooltip producer must reach exactly one Qt test summary: ' + output
    )
    reported = tuple(map(int, totals[0]))
    receipts = [
        (status, name, detail.strip())
        for status, name, detail in re.findall(
            r'^(PASS|FAIL!|SKIP)[ \t]*:[ \t]*(?:edi_app::)?ToolTipStyle::'
            r'(\w+\([^\r\n)]*\))([^\r\n]*)\r?$',
            output,
            re.MULTILINE,
        )
        if status != 'PASS' or not detail.strip()
    ]
    observed = Counter(name for _, name, _ in receipts)
    expected = Counter((*LIFECYCLE, *names))
    assert observed == expected, (
        f'Missing tooltip receipts: {expected - observed}; '
        f'unexpected or repeated receipts: {observed - expected}'
    )
    counts = Counter(status for status, _, _ in receipts)
    assert reported == (counts['PASS'], counts['FAIL!'], 0, 0), (
        'The native tooltip summary must agree with the named receipts and contain no skips'
    )
    failed = counts['FAIL!']
    assert 'QFATAL' not in output and (
        run.returncode == 0 if failed == 0 else 1 <= run.returncode <= failed
    ), (
        'The complete live tooltip census exits only with its declared Qt assertion result: '
        + output
    )
    for status, name, detail in receipts:
        assert status == 'PASS', (
            f'The requested tooltip context reports {status} for {name}: {detail}\n{output}'
        )

    if scope not in CONTROLS:
        scopes = re.findall(r'TOOLTIP_STYLE_SCOPES (\[[^\n]+\])', output)
        assert len(scopes) == 1 and Counter(json.loads(scopes[0])) == Counter(SCOPES), (
            'Each native tooltip data row must have exactly one Python owner: ' + output
        )
        rows = [
            row
            for row in re.findall(r'TOOLTIP_STYLE_CENSUS (\{[^\n]+\})', output)
            if json.loads(row)['scope'] == scope
        ]
        assert len(rows) == 1, 'Every tooltip scope must retain one actual live-tree census'
        census = json.loads(rows[0])
        print('LIVE_TOOLTIP_CENSUS ' + json.dumps(census, sort_keys=True))
        assert census['scope'] == scope and census['declared'] > 0, (
            'Tooltip coverage must identify its actual open context and instantiated app delegates'
        )
        assert census['hovered'] == census['sources'], (
            'Every discovered tooltip source must receive real hover input, or remain unqualified'
        )
        inactive = census.get('inactiveDescriptions', [])
        assert not census['unrendered'] and census['rendered'] >= census['sources'] - len(
            inactive
        ), (
            'Every discovered actual tooltip delegate must render before coverage is claimed; '
            'metadata without a delegate is recorded separately'
        )
