"""Regression pins, not physics oracles: retain the catalogue's fitted values and s.u.

The committed SDK captures predate the product change. The documented machine-record
tolerance is 5e-9 relative / 5e-10 absolute. Admission depends only on the frozen
capture: a candidate cannot evade a comparison by reporting itself undetermined.
"""

import hashlib
import json
import math
import subprocess
import sys
from operator import itemgetter

import pytest

from tests.fixtures.e05_t1.iteration_record import cli_environment
from tests.fixtures.rank_deficiency.catalogue import BASELINE, INPUTS, materialize
from tests.fixtures.tutorial_cases.pins import compare_regression_pin, machine_values
from tests.integration.py.test_e05_t1_fit_result import (
    test_cli_fixture_inventory as check_cli_fixture_inventory,
)

CAPTURES = json.loads(BASELINE.read_text())['cases']


def determined_capture(case):
    errors = [
        float(value) for key, value in case['parameters'].items() if key.endswith('.uncertainty')
    ]
    return bool(errors) and all(math.isfinite(error) and error > 0 for error in errors)


def test_catalogue_regression_inventory_keeps_every_committed_fit_input():
    check_cli_fixture_inventory()
    assert {case['id'] for case in CAPTURES} == {case['id'] for case in INPUTS}, (
        'Every registered CLI fit witness retains its explicit pre-change regression pin'
    )
    assert len(CAPTURES) == len({case['id'] for case in CAPTURES}), (
        'Regression pin identities are unique'
    )


@pytest.mark.parametrize('case', CAPTURES, ids=itemgetter('id'))
def test_catalogue_regression_preserves_pinned_values_and_uncertainties(case, tmp_path):
    if not determined_capture(case):
        pytest.skip('The committed capture already contains undetermined fitted uncertainties')
    quantities = {
        key: {'value': float(value), 'tol_abs': 5e-10, 'tol_rel': 5e-9}
        for key, value in case['parameters'].items()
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
    private = materialize(tmp_path / case['id'], case)
    assert {
        path.relative_to(private).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
        for path in sorted(private.rglob('*'))
        if path.is_file()
    } == case['inputs_sha256'], (
        'The regression fit uses every committed pre-change example byte without a recipe change'
    )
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
