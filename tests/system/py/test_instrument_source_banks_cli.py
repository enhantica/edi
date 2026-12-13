"""The native CLI and Python CLI select and apply the same instrument bank."""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_decode_boundary as decode
from tests.fixtures import instrument_source_banks as witness

ROOT = Path(__file__).resolve().parents[3]


def cli_command(transport):
    if transport == 'native':
        binary = Path(os.environ.get('EDI_CLI_EXECUTABLE', ROOT / 'build/ci/cli/easydiffraction'))
        assert binary.is_file(), 'The real native CLI must exercise the admission boundary.'
        return [str(binary)]
    return [sys.executable, '-m', 'edi']


@pytest.mark.parametrize('transport', ['native', 'python'])
@pytest.mark.parametrize('case', [*witness.CASES, *decode.CASES], ids=lambda case: case.name)
def test_cli_chosen_instrument_source(tmp_path, transport, case):
    witness.stage(tmp_path, case)
    saved = tmp_path / 'receiver'
    shutil.copytree(tmp_path / 'before', saved)
    file = witness.source_path(tmp_path, case)
    disk_before = native.disk_snapshot(saved), native.file_snapshot(file)
    command = cli_command(transport)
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


@pytest.mark.parametrize('transport', ['native', 'python'])
@pytest.mark.parametrize('table', decode.NATIVE_TABLES, ids=lambda table: table.name)
def test_cli_native_table_requires_all_columns(tmp_path, transport, table):
    target = tmp_path / 'candidate'
    control = decode.stage_native_table(target, table)
    source = tmp_path / 'complete.cif'
    source.write_text(control.text)
    original = native.disk_snapshot(target), native.file_snapshot(source)
    command = [*cli_command(transport), 'instrument', 'load', str(target), 'bank', str(source)]
    result = subprocess.run(command, capture_output=True, text=True, timeout=15, check=False)
    assert (native.disk_snapshot(target), native.file_snapshot(source)) == original, (
        'A malformed table receiver and the complete replacement source must remain unchanged.'
    )
    decode.assert_native_refusal(table, result.returncode == 0, result.stderr, target)
