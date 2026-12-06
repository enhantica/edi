"""The native CLI and Python CLI select and apply the same instrument bank."""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_source_banks as witness

ROOT = Path(__file__).resolve().parents[3]


@pytest.mark.parametrize('transport', ['native', 'python'])
@pytest.mark.parametrize('case', witness.CASES, ids=lambda case: case.name)
def test_cli_chosen_instrument_source(tmp_path, transport, case):
    witness.stage(tmp_path, case)
    saved = tmp_path / 'receiver'
    shutil.copytree(tmp_path / 'before', saved)
    file = witness.source_path(tmp_path, case)
    disk_before = native.disk_snapshot(saved), native.file_snapshot(file)
    if transport == 'native':
        binary = Path(os.environ.get('EDI_CLI_EXECUTABLE', ROOT / 'build/ci/cli/easydiffraction'))
        assert binary.is_file(), 'The admitted bank must be exercised through the native CLI.'
        command = [str(binary)]
    else:
        command = [sys.executable, '-m', 'edi']
    command += ['instrument', 'load', str(saved), 'bank', str(file)]
    if case.bank:
        command += ['--bank', case.bank]
    result = subprocess.run(command, capture_output=True, text=True, timeout=15, check=False)
    accepted = result.returncode == 0
    assert native.file_snapshot(file) == disk_before[1], (
        'The CLI must leave the source file intact.'
    )
    if case.diagnostic:
        assert native.disk_snapshot(saved) == disk_before[0], (
            'A refused CLI instrument import must leave the entire project tree untouched.'
        )
        witness.assert_refused(case, tmp_path, accepted, result.stderr)
    else:
        witness.assert_replaced(case, tmp_path, accepted, result.stderr, saved)
