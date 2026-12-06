"""Both CLI loaders obey the coupled instrument constraints."""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures import sparse_instrument as witness

ROOT = Path(__file__).resolve().parents[3]


@pytest.mark.parametrize('transport', ['native', 'python'])
@pytest.mark.parametrize('case', witness.CASES, ids=lambda case: case.name)
def test_cli_sparse_instrument_admission(tmp_path, transport, case):
    witness.stage(tmp_path, case)
    destination = tmp_path / 'after'
    shutil.copytree(tmp_path / 'before', destination)
    if transport == 'native':
        binary = Path(os.environ.get('EDI_CLI_EXECUTABLE', ROOT / 'build/ci/cli/easydiffraction'))
        assert binary.is_file(), 'The native gate runs the actual easydiffraction executable.'
        command = [str(binary)]
    else:
        command = [sys.executable, '-m', 'edi']
    outcome = subprocess.run(
        [*command, 'instrument', 'load', str(destination), 'bank', str(tmp_path / 'update.cif')],
        capture_output=True,
        text=True,
        timeout=15,
        check=False,
    )
    witness.assert_outcome(
        tmp_path, case, outcome.returncode == 0, outcome.stdout + outcome.stderr, destination
    )
