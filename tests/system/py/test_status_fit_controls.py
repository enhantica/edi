"""Exercise the fit shortcuts and results preference in the production window."""

import os
import re
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
CASES = [
    'test_visibility_tracks_analysis_on_every_page',
    'test_unavailable_action_matches_analysis',
    'test_status_start',
    'test_accessible_status_start',
    'test_continue_matches_analysis',
    'test_running_action:status',
    'test_running_action:analysis',
    'test_running_action:pointer-status',
    'test_running_action:pointer-analysis',
    'test_button_style:light',
    'test_button_style:dark',
    'test_preference_default_and_user_store',
    *(
        f'test_results_preference:{kind}-{choice}'
        for kind in ('single', 'scan')
        for choice in ('on', 'off')
    ),
    *(
        f'{action}:{mode}'
        for action in (
            'test_outdated_outcome',
            'test_outdated_results_banner',
            'test_refit_and_undo',
        )
        for mode in ('sequential', 'independent')
    ),
    'test_result_file_admission_guards',
    'test_existing_analysis_start',
    *(
        f'test_scan_controls:{kind}'
        for kind in ('single', 'joint', 'scan', 'independent', 'scan-single')
    ),
    'test_accessible_scan_controls:scan',
    'test_accessible_scan_controls:independent',
    'test_local_scan_uses_normal_fit_bar',
    'test_disabled_style:light',
    'test_disabled_style:dark',
    'test_fit_tooltip:on',
    'test_fit_tooltip:off',
    'test_sidebar_table_uses_available_height',
    'test_existing_completion:single',
    'test_existing_completion:scan',
    *(
        f'test_fit_record_survives_edits:{edit}'
        for edit in ('fitted-value', 'other-bank-held', 'typed-back', 'term-unticked')
    ),
]


# All cases together come near the time limit of one program, so four programs share them.
PARTS = [CASES[start::4] for start in range(4)]


def run_part(cases):
    runner = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert runner.is_file(), (
        'Fit shortcut acceptance requires the actual built Qt application host'
    )
    result = subprocess.run(
        [
            str(runner),
            '-input',
            str(ROOT / 'tests/unit/app/tst_status_fit_controls.qml'),
            *(f'StatusFitControls::{case}' for case in cases),
            '-o',
            '-,txt',
        ],
        cwd=ROOT,
        env={**os.environ, 'QT_QPA_PLATFORM': 'offscreen', 'QT_QUICK_BACKEND': 'software'},
        capture_output=True,
        text=True,
        timeout=600,
        check=False,
    )
    output = result.stdout + result.stderr
    assert 0 <= result.returncode <= len(cases), (
        'The real fit-control host must complete without a crash: ' + output
    )
    outcomes = {}
    for status, function, tag in re.findall(
        r'^(PASS|FAIL!|SKIP)\s*:\s+edi_app::StatusFitControls::(\w+)\(([^)]*)\)',
        output,
        re.MULTILINE,
    ):
        case = function + (':' + tag if tag else '')
        if case not in {'initTestCase', 'cleanupTestCase'}:
            outcomes.setdefault(case, []).append(status)
    assert set(outcomes) == set(cases), (
        'The Qt host executes exactly the requested fit-control actors: ' + output
    )
    assert result.returncode == sum(states != ['PASS'] for states in outcomes.values()), (
        'The Qt exit count agrees with the independently parsed actor failures: ' + output
    )
    return outcomes, output


@pytest.fixture(scope='module')
def fit_control_actors():
    finished = {}

    def of(case):
        part = next(number for number, cases in enumerate(PARTS) if case in cases)
        if part not in finished:
            try:
                finished[part] = run_part(PARTS[part])
            except (AssertionError, OSError, subprocess.SubprocessError) as failure:
                # Kept, so that a hanging program is not started again by every case of its part.
                finished[part] = failure
        if isinstance(finished[part], Exception):
            raise finished[part]
        return finished[part]

    return of


@pytest.mark.parametrize('case', CASES)
def test_status_fit_contract(fit_control_actors, case):
    outcomes, output = fit_control_actors(case)
    assert outcomes[case] == ['PASS'], (
        'The status Fit shortcut, outcome button and results preference meet their app contract: '
        + case
        + '\n'
        + output
    )
