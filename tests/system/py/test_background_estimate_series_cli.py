"""Existing CLIs obey the saved term cap without new estimation flags."""

import subprocess
import sys
from decimal import Decimal
from pathlib import Path

import edi as engine
import gemmi
import pytest

from tests.fixtures.background_estimate.series import project, terms
from tests.fixtures.background_estimate.settings import DEFAULTS, read_settings, write_settings

ROOT = Path(__file__).resolve().parents[3]


@pytest.mark.parametrize('kind', ['polynomial', 'chebyshev'])
@pytest.mark.parametrize('cap', [2, 6])
def test_saved_auto_series_cap_agrees_between_cli_and_python(tmp_path, kind, cap):
    source = project(tmp_path / 'input', kind)
    settings = {
        **DEFAULTS,
        'method': 'arpls',
        'width': 6.0,
        'smoothness': 1000.0,
        'in_peaks': 'move',
        'max_terms': cap,
        'use_model': False,
    }
    write_settings(source, settings)
    original_terms = terms(source)
    original_settings = read_settings(source)
    loaded = engine.Project.load(source)
    loaded.analysis.calculate()
    loaded.save_as(tmp_path / 'python')
    command = [sys.executable, '-m', 'edi', 'calc', str(source)]
    completed = subprocess.run(command, capture_output=True, text=True, timeout=4, check=False)
    assert completed.returncode == 0, (
        'The existing calc command must estimate each series using its saved cap: '
        + completed.stderr
    )
    cli = gemmi.cif.read_file(str(source / 'experiments/bank.edi')).sole_block()
    saved = gemmi.cif.read_file(str(tmp_path / 'python/experiments/bank.edi')).sole_block()
    cli_values = list(cli.find_values('_data_calc.intensity_calc'))
    assert len(cli_values) == len(loaded.experiment.data.two_theta), (
        'Default calc publishes a calculated value for every input point'
    )
    for index, (cli_token, python_token) in enumerate(
        zip(cli_values, saved.find_values('_data.intensity_calc'), strict=True)
    ):
        actual, expected = Decimal(cli_token), Decimal(python_token)
        # Both CIF writers publish six significant digits. Their rounding can
        # place a value on opposite sides of the same last printed digit.
        resolution = Decimal(1).scaleb(max(actual.adjusted(), expected.adjusted()) - 5)
        assert abs(actual - expected) <= resolution, (
            f'CLI and Python agree at saved precision on point {index} using the saved cap: '
            f'{cli_token} versus {python_token}'
        )
    assert len(terms(tmp_path / 'python')) == (2 if cap == 2 else 4), (
        'The reference estimate detects the cubic order or stops at the exact two-term cap'
    )
    assert terms(source) == original_terms and read_settings(source) == original_settings, (
        'Default calc preserves the authored background terms and automatic settings'
    )
    assert 'calculated with a newly estimated background' in completed.stderr, (
        'Default calc tells the user that it used a new estimate in memory'
    )
