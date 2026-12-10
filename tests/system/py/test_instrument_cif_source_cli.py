"""Both CLI loaders enforce the complete CIF instrument source boundary."""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures import instrument_cif_source as witness

ROOT = Path(__file__).resolve().parents[3]


@pytest.mark.parametrize('transport', ['native', 'python'])
@pytest.mark.parametrize('case', witness.CASES, ids=lambda case: case.name)
def test_cli_complete_instrument_source(tmp_path, transport, case):
    witness.stage(tmp_path, case)
    destination = tmp_path / 'receiver'
    before = tmp_path / 'before'
    shutil.copytree(before, destination)
    disk_before = witness.disk_snapshot(destination)
    source = tmp_path / 'source.cif'
    source_before = witness.file_snapshot(source)
    if transport == 'native':
        binary = Path(os.environ.get('EDI_CLI_EXECUTABLE', ROOT / 'build/ci/cli/easydiffraction'))
        assert binary.is_file(), 'The native gate runs the actual easydiffraction executable.'
        command = [str(binary)]
    else:
        command = [sys.executable, '-m', 'edi']
    outcome = subprocess.run(
        [*command, 'instrument', 'load', str(destination), 'bank', str(source)],
        capture_output=True,
        text=True,
        timeout=15,
        check=False,
    )
    accepted = outcome.returncode == 0
    assert witness.file_snapshot(source) == source_before, (
        'Instrument load must leave the CIF source intact.'
    )
    if case.missing:
        assert witness.disk_snapshot(destination) == disk_before, (
            'A refused CLI command must neither rewrite the saved project nor leave scratch files.'
        )
        witness.assert_refused(case, accepted, outcome.stderr, tmp_path)
        assert len(re.findall(r'(?im)^edi instrument(?: load)?:', outcome.stderr)) == 1, (
            'The CLI must emit one instrument error containing the complete missing item list.'
        )
    else:
        witness.assert_replaced(
            case, accepted, outcome.stdout + outcome.stderr, before, destination
        )
