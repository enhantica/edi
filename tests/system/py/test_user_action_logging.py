"""Info receipts for real user actions, with a private identity and no network."""

import os
import re
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
CASES = [
    *[
        'shared_control_has_one_private_info_receipt:' + kind
        for kind in (
            'button',
            'tab',
            'combobox',
            'checkbox',
            'numeric',
            'message',
            'name',
            'email',
            'affiliation',
            'project-title',
            'project-description',
        )
    ],
    *[
        'workflow_action_has_an_info_receipt:' + kind
        for kind in (
            'page',
            'tab',
            'project-create',
            'project-open',
            'project-save',
            'structure-add',
            'structure-remove',
            'experiment-add',
            'experiment-remove',
            'fit',
            'tutorial',
            'feedback',
        )
    ],
]

# How Qt Test marks a row's result; the other lines of a row are its messages.
RESULTS = {'PASS', 'FAIL', 'SKIP', 'XPASS', 'XFAIL', 'BPASS', 'BFAIL', 'BXPASS', 'BXFAIL'}


@pytest.fixture(scope='module')
def action_receipts(tmp_path_factory, request):
    # One real host runs every original Qt data row, each with its own init/cleanup.
    # Amortize process/QML startup; retain the complete transcript for every assertion.
    home = tmp_path_factory.mktemp('action-receipts') / 'SyntheticLogUser8274'
    home.mkdir()
    runner = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert runner.is_file(), 'Action receipt checks require the real Qt application host'
    requested = [
        item.callspec.params['case']
        for item in request.session.items
        if item.path == request.node.path
    ]
    return subprocess.run(
        [
            str(runner),
            '-input',
            str(ROOT / 'tests/unit/app/tst_user_action_logging.qml'),
            '-o',
            '-,txt',
            *['UserActionLogging::test_' + case for case in requested],
        ],
        capture_output=True,
        text=True,
        check=False,
        timeout=300,
        env={
            **os.environ,
            'HOME': str(home),
            'USER': home.name,
            'LOGNAME': home.name,
            'USERNAME': home.name,
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
        },
    )


@pytest.mark.parametrize('case', CASES)
def test_real_user_action_receipts(case, action_receipts):
    output = action_receipts.stdout + action_receipts.stderr
    function, _, tag = case.partition(':')
    row = re.escape(f'::UserActionLogging::test_{function}({tag})')
    # Each row answers for itself: one that fails, or a run that ends before it, does not redden
    # the others.
    lines = re.findall(rf'^(\w+)!?\s*: \w+{row}(.*(?:\n[ ]+.*)*)', output, re.MULTILINE)
    results = [(kind, text.strip()) for kind, text in lines if kind in RESULTS]
    assert results, (
        f'The run reports a result for this row; it ended with {action_receipts.returncode}: '
        + output[-2000:]
    )
    assert [kind for kind, _ in results] == ['PASS'], (
        'A real user action writes its private Info receipt: '
        + '; '.join(f'{kind} {text}' for kind, text in results)
    )
