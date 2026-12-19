"""Start a real joint fit with the Analysis parameter table visible."""

import os
import subprocess
import sys

from tests.integration.app.test_e04_t1_projects import APP_TESTS, ROOT, runner


def test_joint_fit_from_analysis_keeps_the_app_alive():
    env = dict(os.environ)
    if sys.platform == 'darwin':
        env.pop('QT_QPA_PLATFORM', None)
        env.pop('QT_QUICK_BACKEND', None)
    else:
        env.update(QT_QPA_PLATFORM='offscreen', QT_QUICK_BACKEND='software')

    case = 'ApplicableFittingModes::test_joint_fit_from_analysis_parameters'
    run = subprocess.run(
        [str(runner()), '-input', str(APP_TESTS / 'tst_fitting_modes.qml'), case],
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
