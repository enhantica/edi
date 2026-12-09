"""Build two synthetic file inventories and replay the native integration case."""

import os
import shutil
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[3]
CASE = ROOT / 'tests/integration/app/tst_scan_fit_scaling.qml'
CASE_RECEIPT = 'PASS   : edi_app::ScanFitScaling::test_fitted_result_work_stays_flat()'


def main(runner):
    with TemporaryDirectory(prefix='edi-scan-scaling-') as scratch:
        fixture = ROOT / 'tests/fixtures/correlations/scan-sequential'
        for files in (200, 2000):
            project = shutil.copytree(fixture, Path(scratch) / str(files))
            scans = project / 'experiments/scan'
            for index in range(3, files + 1):
                os.link(scans / '01.xy', scans / f'{index:04d}.xy')
        completed = subprocess.run(
            [runner, '-input', str(CASE), '-o', '-,txt'],
            env={
                **os.environ,
                'QT_QPA_PLATFORM': 'offscreen',
                'QT_QUICK_BACKEND': 'software',
                'OMP_NUM_THREADS': '1',
                'EDI_SCAN_SCALING_PROJECTS': scratch,
            },
            capture_output=True,
            text=True,
            timeout=15,
            check=False,
        )
    print(completed.stdout, end='')
    print(completed.stderr, end='', file=sys.stderr)
    if completed.returncode or CASE_RECEIPT not in completed.stdout:
        sys.exit('A real sequential fit must deliver bounded owner-thread work at both scan sizes')
    if os.environ.get('GITHUB_ACTIONS') == 'true':
        expected = os.environ.get('GITHUB_SHA', '')
        if not expected or f'built at {expected}\n' not in completed.stdout:
            sys.exit('Scan fit scaling requires the same-head clean CI app')


if __name__ == '__main__':
    main(sys.argv[1])
