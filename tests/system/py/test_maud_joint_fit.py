"""Joint MAUD fit dispatch through the reopened native project."""

import os
import subprocess
import sys
from pathlib import Path

import edi
import pytest

from tests.fixtures.legacy_powder_projects.maud import joint_fit


def _native_cli():
    suffix = '.exe' if sys.platform == 'win32' else ''
    build = Path(edi._edi.__file__).resolve().parents[2]
    path = Path(os.environ.get('EDI_NATIVE_CLI', build / 'cli' / f'easydiffraction{suffix}'))
    assert path.is_file(), 'The MAUD CLI gate requires the compiled edi command.'
    return str(path)


@pytest.mark.parametrize('entry', ['python', 'python-cli', 'native-cli'])
def test_maud_normal_fit_includes_both_datasets_after_reopen(tmp_path, entry):
    # MAUD 3.09 Sample accumulates the measured rows of every active dataset.
    native = joint_fit.materialize(tmp_path)
    if entry == 'python':
        reopened = edi.Project.load(native)
        result = reopened.analysis.fit()
        participants = {bank.name: bank.n_points for bank in result.banks}
    else:
        command = [sys.executable, '-m', 'edi'] if entry == 'python-cli' else [_native_cli()]
        completed = subprocess.run(
            [
                *command,
                'fit',
                str(native),
                '--dry',
                '--report',
                'machine',
                '--verbosity',
                'full',
                '--threads',
                '1',
            ],
            capture_output=True,
            text=True,
            timeout=15,
            check=False,
        )
        assert completed.returncode == 0, f'The normal CLI fit must execute: {completed.stderr}'
        record = dict(line.split('=', 1) for line in completed.stdout.splitlines() if '=' in line)
        participants = {
            key.removeprefix('bank.').removesuffix('.n_points'): int(value)
            for key, value in record.items()
            if key.startswith('bank.') and key.endswith('.n_points')
        }
        assert record.get('mode') == 'joint', 'The normal CLI fit must report joint mode.'
    assert participants == {'lab': 8, 'repeat': 7}, (
        'The fit must consume each computed dataset with its own observation count.'
    )
