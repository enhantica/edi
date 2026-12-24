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

import pytest

from tests.fixtures.e05_t1.iteration_record import cli_environment
from tests.fixtures.rank_deficiency.catalogue import BASELINE, INPUTS, materialize
from tests.fixtures.tutorial_cases.pins import compare_regression_pin, machine_values
from tests.integration.py.test_e05_t1_fit_result import (
    test_cli_fixture_inventory as check_cli_fixture_inventory,
)
from tests.system.py.test_c09_t9_output_contract_and_cli import _crysta_cli  # noqa: PLC2701

CAPTURES = json.loads(BASELINE.read_text())['cases']
YAP = 'pd-neut-cwl_yap-spodi_3k'


# These complete seeded fits exceeded the runtime limit for the system tier when run serially.
# Keep the rest of the same catalogue in PR CI. The slow cadence uses the identical fit.
SLOW_CASES = {
    'consumer-pd-neut-tof_cecoal-polaris',
    'consumer-pd-neut-tof_ho2bacuo5-wish',
    'consumer-pd-neut-tof_lbco-si-mcstas',
    'consumer-pd-neut-tof_ncaf-wish-5bank_start-5',
    'consumer-pd-neut-tof_ncaf-wish-5bank_start-fullprof',
    'consumer-pd-neut-tof_ncaf-wish',
    'consumer-pd-xray-cwl_sucrose-11bm',
    'engine-pd-neut-tof_ho2bacuo5-wish',
    'engine-pd-neut-tof_ncaf-wish-5bank_start-5',
    'engine-pd-neut-tof_ncaf-wish',
    'engine-pd-xray-cwl_sucrose-11bm',
}


def catalogue_cases(*, slow):
    for surface in ('engine', 'consumer'):
        for case in CAPTURES:
            case_id = f'{surface}-{case["id"]}'
            if (case_id in SLOW_CASES) == slow:
                yield pytest.param(case, surface, id=case_id)


def determined_capture(case, surface):
    errors = [
        float(value)
        for key, value in case['parameters'][surface].items()
        if key.endswith('.uncertainty')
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
    assert {
        f'{surface}-{case["id"]}' for surface in ('engine', 'consumer') for case in CAPTURES
    } >= SLOW_CASES, 'The slow cadence names only registered surface and fit pairs'


@pytest.mark.parametrize(('case', 'surface'), catalogue_cases(slow=False))
def test_catalogue_regression_preserves_pinned_values_and_uncertainties(case, surface, tmp_path):
    compare_catalogue_fit(case, surface, tmp_path)


def compare_catalogue_fit(case, surface, tmp_path):
    if not determined_capture(case, surface):
        pytest.skip('The committed capture already contains undetermined fitted uncertainties')
    quantities = {
        key: {'value': float(value), 'tol_abs': 5e-10, 'tol_rel': 5e-9}
        for key, value in case['parameters'][surface].items()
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
    assert catalogue_input_hashes(private, case['id']) == case['inputs_sha256'], (
        'The regression fit retains every captured input byte after accounting for the authored '
        'YAP padding and region change'
    )
    command = [str(_crysta_cli())] if surface == 'engine' else [sys.executable, '-m', 'edi']
    report = [] if surface == 'engine' else ['--report', 'machine']
    run = subprocess.run(
        [*command, 'fit', str(private), '--dry', '--verbosity', 'full', *report],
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
    actual = machine_values(run.stdout)
    assert int(actual['n_free']) == case['n_free'][surface], (
        'Each surface retains its own pre-change selection of independent fit parameters'
    )
    compare_regression_pin(actual, quantities)


def catalogue_input_hashes(project, case_id):
    observed = {}
    for path in sorted(project.rglob('*')):
        if not path.is_file():
            continue
        relative = path.relative_to(project).as_posix()
        contents = path.read_bytes()
        if case_id == YAP and relative == 'experiments/spodi.edi':
            header = b'loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'
            padding = ''.join(
                f'{channel / 20:.2f}'.rstrip('0').rstrip('.') + ' 0 0\n'
                for channel in range(40, 80)
            ).encode()
            current = b'1 153.95 180\n\n' + header + padding
            captured = b'1 0 4\n2 153.95 180\n\n' + header
            assert contents.count(current) == 1, (
                'YAP replaced its authored leading interval with the forty explicit zero-weight '
                'rows from 2 to 3.95 and retained the trailing interval'
            )
            # Reverse the intended change for the hash. The fit receives the current file.
            contents = contents.replace(current, captured, 1)
        observed[relative] = hashlib.sha256(contents).hexdigest()
    return observed
