"""Regression pins, not physics oracles: retain the catalogue's fitted values and s.u.

The README of the captures says when each one was recorded. The documented machine-record
tolerance is 5e-9 relative / 5e-10 absolute. Admission depends only on the frozen
capture: a candidate cannot evade a comparison by reporting itself undetermined.
A case that stores its reduced chi-square is held to a bound of fit_bound.py, because a change of
the path alone moves its last digits; both programs must then agree within that tolerance.
"""

import hashlib
import json
import math
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

import pytest

from tests.fixtures.e05_t1.iteration_record import cli_environment
from tests.fixtures.rank_deficiency.catalogue import BASELINE, INPUTS, materialize
from tests.fixtures.rank_deficiency.fit_bound import departures, open_end_departures
from tests.fixtures.tutorial_cases.pins import compare_regression_pin, machine_values
from tests.integration.py.test_e05_t1_fit_result import (
    test_cli_fixture_inventory as check_cli_fixture_inventory,
)
from tests.system.py.test_c09_t9_output_contract_and_cli import _crysta_cli  # noqa: PLC2701

CAPTURES = json.loads(BASELINE.read_text())['cases']
MOVED = json.loads(BASELINE.with_name('moved_fits.json').read_text())
YAP = 'pd-neut-cwl_yap-spodi_3k'
STRAIN_UNIT = 4e-12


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
        'Every registered CLI fit witness retains its explicit regression pin'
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
    if case['id'] == 'pd-neut-cwl_lbco-hrpt_start-2':
        # March r is 1.000343384 here, with s.u. 3.4557. The nearly isotropic direction
        # is poorly determined, and the faster engine moves its s.u. by about 6e-9 relative.
        quantities['param.march_r.uncertainty']['tol_rel'] = 1e-8
    for key, row in quantities.items():
        if '.microstructure_strain_coefficient.' in key:
            # Recorded as FullProf's S_HKL. The program now gives the variance of 1/d^2, in
            # 1/angstrom^4. Both bounds are converted with the value, so they are as strict.
            row['value'] *= STRAIN_UNIT
            row['tol_abs'] *= STRAIN_UNIT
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
    actual = catalogue_fit(case, surface, tmp_path)
    if 'reduced_chi_square' not in case:
        compare_regression_pin(actual, quantities)
        return
    stored = {'reduced_chi_square': case['reduced_chi_square'], **case['parameters'][surface]}
    if 'open_end' in case:
        assert open_end_departures(stored, actual, case['open_end']) == [], (
            'The fit ends no higher than the stored one and at the same determined parameters'
        )
        return
    assert departures(stored, actual) == [], (
        'The fit ends no higher than the stored one and at the same parameters and uncertainties'
    )


def bounded_cases(*, slow):
    for case in CAPTURES:
        if 'reduced_chi_square' in case and (f'consumer-{case["id"]}' in SLOW_CASES) == slow:
            yield pytest.param(case, id=case['id'])


@pytest.mark.parametrize('case', list(bounded_cases(slow=False)))
def test_both_programs_end_a_catalogue_fit_at_the_same_numbers(case, tmp_path):
    compare_both_programs(case, tmp_path)


def compare_both_programs(case, tmp_path):
    with ThreadPoolExecutor(2) as pool:  # side by side, within the time limit of one test
        engine, consumer = pool.map(
            lambda surface: catalogue_fit(case, surface, tmp_path / surface),
            ('engine', 'consumer'),
        )
    names = ['reduced_chi_square', *case['parameters']['engine']]
    compare_regression_pin(
        consumer,
        {
            name: {'value': float(engine[name]), 'tol_abs': 5e-10, 'tol_rel': 5e-9}
            for name in names
        },
    )


@pytest.mark.parametrize('name', MOVED)
def test_the_fit_bound_refuses_a_catalogue_fit_that_moved(name):
    stored, moved = MOVED[name]['stored'], MOVED[name]['moved']
    assert departures(stored, stored) == [], 'A fit that ends where it did is accepted'
    assert departures(stored, moved), 'A fit that ended elsewhere is refused'
    change = float(moved['reduced_chi_square']) / float(stored['reduced_chi_square']) - 1
    assert ('reduced_chi_square' in departures(stored, moved)) == (
        change > 1e-6 or change < -1e-4
    ), 'Chi-square itself refuses a fit that is worse, and one better than a new path can make it'
    case = next(case for case in CAPTURES if case['id'] == name)
    if 'open_end' in case:
        kept = {'reduced_chi_square': case['reduced_chi_square'], **case['parameters']['engine']}
        assert open_end_departures(kept, kept, case['open_end']) == [], (
            'The wider bound of this case accepts the end it was recorded at'
        )
        assert open_end_departures(kept, stored, case['open_end']), (
            'The wider bound of this case refuses the end recorded before'
        )


@pytest.mark.parametrize(
    ('part', 'change', 'refused'),
    [
        ('chi_square', 2e-6, True),
        ('chi_square', 5e-7, False),
        ('chi_square', -2e-4, True),
        ('chi_square', -5e-5, False),
        ('value', 0.11, True),
        ('value', 0.09, False),
        ('uncertainty', 0.011, True),
        ('uncertainty', 0.009, False),
    ],
)
def test_each_part_of_the_fit_bound_decides_alone(part, change, refused):
    stored = MOVED['pd-xray-cwl_pbso4-lab']['stored']
    value = next(name for name in stored if name.endswith('.value'))
    error = value.removesuffix('value') + 'uncertainty'
    name = {'chi_square': 'reduced_chi_square', 'value': value, 'uncertainty': error}[part]
    number = float(stored[name])
    step = change * float(stored[error]) if part == 'value' else change * number
    found = departures(stored, {**stored, name: repr(number + step)})
    assert found == ([name] if refused else []), (
        'A fit that differs in one number only is judged by the bound of that number'
    )


@pytest.mark.parametrize(
    ('name', 'change', 'refused'),
    [
        ('param.cell_length_a.value', 1.1, True),
        ('param.cell_length_a.value', 0.9, False),
        ('param.background[4].value', 8, False),
        ('param.cell_length_a.uncertainty', 0.11, True),
        ('param.cell_length_a.uncertainty', -0.09, False),
        ('param.background[4].uncertainty', 0.5, False),
    ],
)
def test_an_open_end_holds_its_determined_values(name, change, refused):
    case = next(case for case in CAPTURES if 'open_end' in case)
    stored = {'reduced_chi_square': case['reduced_chi_square'], **case['parameters']['engine']}
    # A value moves by a share of its uncertainty, an uncertainty by a share of itself.
    step = change * float(stored[name.rpartition('.')[0] + '.uncertainty'])
    end = {**stored, name: repr(float(stored[name]) + step)}
    assert open_end_departures(stored, end, case['open_end']) == ([name] if refused else []), (
        'Only what every start leads to is held: a value within its uncertainty, that within 10 %'
    )
    chi = float(stored['reduced_chi_square'])
    refusal = ['reduced_chi_square']
    for rise, found in ((2e-4, refusal), (5e-5, []), (-0.019, []), (-0.021, refusal)):
        end = {**stored, 'reduced_chi_square': repr(chi * (1 + rise))}
        assert open_end_departures(stored, end, case['open_end']) == found, (
            'Chi-square may rise by no more than the change that ends a fit, and fall by 2 %'
        )


def catalogue_fit(case, surface, tmp_path):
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
    # edi reports the chi-square of the pattern it calculates after the fit; take the fit's own.
    last = f'iter.{actual["iterations"]}.reduced_chi_square'
    return {**actual, 'reduced_chi_square': actual[last]}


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
