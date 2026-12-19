"""Start a real joint fit with the Analysis parameter table visible."""

import os
import subprocess
import sys
from pathlib import Path

from tests.integration.app.test_e04_t1_projects import ROOT, runner

JOINT_FIT_QML = Path(__file__).with_name('native') / 'tst_joint_fit.qml'


def test_joint_fit_from_analysis_keeps_the_app_alive():
    case = 'JointFitFromAnalysis::test_joint_fit_from_analysis_parameters'
    command = [str(runner()), '-input', str(JOINT_FIT_QML), case]
    env = dict(os.environ)
    if sys.platform == 'darwin':
        for key in ('QT_QPA_PLATFORM', 'QT_QUICK_BACKEND', 'QSG_RHI_BACKEND'):
            env.pop(key, None)
        command = [
            'bash',
            '-ec',
            'source tools/ci/app-platform.sh; app_capture_platform joint-fit; exec "$@"',
            'joint-fit',
            *command,
        ]
    else:
        env.update(QT_QPA_PLATFORM='offscreen', QT_QUICK_BACKEND='software')

    run = subprocess.run(
        command,
        cwd=ROOT,
        env=env,
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    output = run.stdout + run.stderr
    assert run.returncode == 0 and f'PASS   : edi_app::{case}()' in output, (
        'The native app must finish a real joint fit on the Analysis page: ' + output
    )
