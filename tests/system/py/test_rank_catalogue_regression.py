"""Regression pins, not physics oracles: retain the catalogue's fitted values and s.u.

The committed CLI captures predate this change. Their documented machine-record
tolerance is 5e-9 relative / 5e-10 absolute. Admission depends only on the frozen
capture: a candidate cannot evade a comparison by reporting itself undetermined.
"""

import json
import math
import shutil
import subprocess
import sys
from operator import itemgetter
from pathlib import Path

import pytest

from tests.fixtures.e05_t1.iteration_record import cli_environment, pin_declared_descent
from tests.fixtures.tutorial_cases.pins import compare_regression_pin, machine_values

ROOT = Path(__file__).resolve().parents[3]
CAPTURES = json.loads((ROOT / 'tests/fixtures/e05_t1/cli.json').read_text())['cases']


def determined_capture(case):
    errors = [p['uncertainty'] for p in case['parameters'] if p['free']]
    return bool(errors) and all(
        error is not None and math.isfinite(error) and error > 0 for error in errors
    )


@pytest.mark.parametrize('case', CAPTURES, ids=itemgetter('id'))
def test_catalogue_regression_preserves_pinned_values_and_uncertainties(case, tmp_path):
    if not determined_capture(case):
        pytest.skip('The committed capture already contains undetermined fitted uncertainties')
    quantities = {
        key: {'value': float(value), 'tol_abs': 5e-10, 'tol_rel': 5e-9}
        for key, value in case['record'].items()
        if key.startswith('param.') and key.endswith(('.value', '.uncertainty'))
    }
    values = {key.removesuffix('.value') for key in quantities if key.endswith('.value')}
    errors = {
        key.removesuffix('.uncertainty') for key in quantities if key.endswith('.uncertainty')
    }
    assert values and values == errors, (
        'Each determined catalogue regression pin covers both values and uncertainties'
    )
    assert all(math.isfinite(row['value']) for row in quantities.values()), (
        'The committed determined-fit pin supplies finite values and uncertainties'
    )
    private = tmp_path / 'project'
    shutil.copytree(ROOT / case['path'], private)
    pin_declared_descent(private / 'analysis/analysis.edi', case['record']['descent'])
    run = subprocess.run(
        [
            sys.executable,
            '-m',
            'edi',
            'fit',
            str(private),
            '--dry',
            '--report',
            'machine',
            '--verbosity',
            'full',
        ],
        env=cli_environment(),
        capture_output=True,
        text=True,
        check=False,
        timeout=1800,
    )
    assert run.returncode == 0, (
        'The real catalogue fit must finish before comparing its regression pin: '
        + case['id']
        + '\n'
        + run.stdout
        + run.stderr
    )
    compare_regression_pin(machine_values(run.stdout), quantities)
