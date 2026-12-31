"""Exercise the actual window's shared chart, navigation and deferred drawing."""

import os
import subprocess
from pathlib import Path

import pytest

from tests.fixtures.side_by_side import run_all

ROOT = Path(__file__).resolve().parents[3]
CASES = {
    'observer_control': ['test_actual_chart_observers_and_input'],
    'structure_tab': ['test_structure_pattern_requires_experiment'],
    'identity': ['test_all_hosts_follow_one_shared_view'],
    'state': [
        f'test_view_change_follows_every_page:{page}'
        for page in ('experiment', 'analysis', 'structure')
    ]
    + [
        f'test_toolbar_toggles_follow_every_page:{page}-{button}'
        for page in ('experiment', 'analysis', 'structure')
        for button in (
            'legend',
            'hover',
            'structureCurves',
            'includedRange',
            'subtractBackground',
            'pan',
            'zoom',
        )
    ],
    'hidden_work': ['test_hidden_pages_do_no_chart_work'],
}


@pytest.fixture(scope='module')
def shared_chart_receipts(request, tmp_path_factory):
    binary = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert binary.is_file(), 'Shared-chart acceptance requires the current native Qt test host'
    selected = {
        item.callspec.params['group']
        for item in request.session.items
        if item.module is request.module and hasattr(item, 'callspec')
    }
    folder = tmp_path_factory.mktemp('shared-pattern-chart')
    # Each case is a program of its own; side by side they fit the set-up's time.
    wanted = [
        (group, case) for group, cases in CASES.items() if group in selected for case in cases
    ]
    script = str(ROOT / 'tests/unit/app/tst_shared_pattern_chart.qml')
    commands = [
        [str(binary), '-input', script, '-o', '-,txt', 'SharedPatternChart::' + case]
        for _, case in wanted
    ]
    environments = [
        {
            **os.environ,
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
            'XDG_CACHE_HOME': str(folder / f'cache-{number}'),
            'XDG_CONFIG_HOME': str(folder / f'config-{number}'),
        }
        for number in range(len(wanted))
    ]
    receipts = {group: [] for group, _ in wanted}
    # Each toolbar actor visits every page for one toggle.
    for (group, case), run in zip(wanted, run_all(commands, environments, 120), strict=True):
        if isinstance(run, subprocess.TimeoutExpired):
            said = b''.join(part or b'' for part in (run.stdout, run.stderr))
            text = said.decode(errors='replace') + '\nThe shared-chart actor exceeded its watchdog'
            part = (124, text)
        else:
            part = (run.returncode, run.stdout + run.stderr)
        receipts[group].append(part)
        print(f'Shared-chart phase {case}: status={part[0]}', flush=True)
        print(part[1], flush=True)
    return receipts


@pytest.mark.parametrize('group', CASES)
def test_shared_chart_acceptance(shared_chart_receipts, group):
    parts = shared_chart_receipts[group]
    assert parts and len(parts) == len(CASES[group]), (
        'Every requested shared-chart phase must produce its own receipt'
    )
    for case, (status, output) in zip(CASES[group], parts, strict=True):
        assert status == 0, 'The actual shared-chart view satisfies its acceptance: ' + output
        name, _, tag = case.partition(':')
        witness = f'::SharedPatternChart::{name}(' + (tag + ')' if tag else ')')
        assert witness in output and '0 failed' in output, (
            'The shared-chart actor executes the requested real acceptance case: ' + output
        )
        assert not any(line.startswith('SKIP') for line in output.splitlines()), (
            'Shared-chart requirements cannot pass through skipped cases'
        )
