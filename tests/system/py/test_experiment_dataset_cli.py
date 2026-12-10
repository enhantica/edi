"""The public CLI reads and writes every bank of a banked dataset."""

import os
import subprocess
import sys

import edi

from tests.integration.py.test_experiment_dataset_persistence import (
    BANKS,
    WISH,
    assert_experiment_blocks,
    assert_wish,
)


def test_cli_preserves_datasets_through_calculation_and_save(tmp_path):
    destination = tmp_path / 'cli-save'
    result = subprocess.run(
        [
            sys.executable,
            '-m',
            'edi',
            'calc',
            str(WISH),
            '--output',
            str(destination),
            '--verbosity',
            'off',
            '--threads',
            '1',
        ],
        env={**os.environ, 'OMP_NUM_THREADS': '1'},
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
    )
    assert result.returncode == 0, (
        'The public CLI opens and saves the WISH setup: ' + result.stderr
    )
    assert_experiment_blocks(destination, 'wish', BANKS, dataset_id='wish')
    assert_wish(edi.Project.load(destination))
