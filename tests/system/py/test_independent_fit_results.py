# SPDX-License-Identifier: BSD-3-Clause
"""The independent fit owns one summary and one row per experiment."""

import csv
import math
import os
import re
import subprocess
import sys
from decimal import Decimal
from pathlib import Path
from typing import NamedTuple

import edi as engine
import gemmi
import pytest

from tests.fixtures.independent_experiments.reference import (
    BANKS,
    observations,
    optimum,
    project_files,
)
from tests.fixtures.joint_series import cases

RESULTS = ('results.csv', 'results_experiments.csv')
JOINT_WEIGHTS = {'amber': 0.2, 'copper': 0.7, 'violet': 3.2}


def command_fit(root, *, mode='independent', success=True, dry=False):
    args = [
        sys.executable,
        '-m',
        'edi',
        'fit',
        str(root),
        '--report',
        'machine',
        '--verbosity',
        'full',
    ]
    if dry:
        args.append('--dry')
    run = subprocess.run(
        args,
        capture_output=True,
        text=True,
        check=False,
        timeout=30,
        env={**os.environ, 'OMP_NUM_THREADS': '1', 'OPENBLAS_NUM_THREADS': '1'},
    )
    assert run.returncode == 0, 'The public fit command completes: ' + run.stdout + run.stderr
    record = dict(line.split('=', 1) for line in run.stdout.splitlines() if '=' in line)
    assert record['mode'] == mode, 'The command identifies the mode it actually fitted'
    assert int(record['n_points_fitted']) > 0, 'The command completes an actual measured fit'
    assert record['converged'] == str(success).lower(), (
        'The command reports the convergence of the complete operation'
    )


@pytest.fixture
def fit_saved():
    return command_fit


def result_rows(root, name):
    path = root / 'analysis' / name
    assert path.is_file(), f'The fit publishes {name}'
    with path.open(newline='') as stream:
        return list(csv.DictReader(stream))


def record_bytes(root):
    return {name: (root / 'analysis' / name).read_bytes() for name in RESULTS}


def occupancy(model, bank):
    phase = BANKS[bank]['phase']
    structure = next(item for item in model.structures if item.name == phase)
    return next(site.occupancy for site in structure.atom_sites if site.id == 'Ni')


def two_digits(value):
    return Decimal(f'{value:.2g}')


def six_digits(value):
    return float(f'{value:.6g}')


class Residuals(NamedTuple):
    points: int
    chi: float
    norm: float
    difference: float
    signal: float
    absolute_step: float
    weighted_step: float


def check_factors(row, residuals, dof):
    # The record can be computed before the occupancy's last digit is rounded
    # on save. Bound its effect on the two residual norms independently.
    expected_rp = residuals.difference / residuals.signal
    rp_step = residuals.absolute_step / residuals.signal
    expected_rwp = math.sqrt(residuals.chi / residuals.norm)
    rwp_step = residuals.weighted_step / math.sqrt(residuals.norm)
    assert (
        six_digits(max(0.0, expected_rp - rp_step))
        <= float(row['fit_result.r_p'])
        <= six_digits(expected_rp + rp_step)
    ), 'Rp follows the absolute intensity residuals of the same observations'
    assert (
        six_digits(max(0.0, expected_rwp - rwp_step))
        <= float(row['fit_result.r_wp'])
        <= six_digits(expected_rwp + rwp_step)
    ), 'Rwp follows the squared intensity residuals with their own uncertainties'
    expected = math.sqrt(dof / residuals.norm)
    assert Decimal(row['fit_result.r_exp']) == Decimal(f'{expected:.6g}'), (
        'Rexp uses the free parameters of the observations this row covers'
    )


def residuals_for(name, value, refined):
    occupancy_value = float(value)
    half_digit = 0.5 * 10 ** Decimal(value).as_tuple().exponent if refined else 0.0
    square_step = half_digit * (2 * abs(occupancy_value) + half_digit)
    # The authored P1 basis includes the fixed scale and Debye-Waller term.
    operands = observations(name)
    return Residuals(
        points=len(operands),
        chi=math.fsum(
            ((y - basis * occupancy_value**2) / sigma) ** 2 for _, basis, y, sigma in operands
        ),
        norm=math.fsum((y / sigma) ** 2 for _, _, y, sigma in operands),
        difference=math.fsum(abs(y - basis * occupancy_value**2) for _, basis, y, _ in operands),
        signal=math.fsum(abs(y) for _, _, y, _ in operands),
        absolute_step=square_step * math.fsum(basis for _, basis, _, _ in operands),
        weighted_step=square_step
        * math.hypot(*(basis / sigma for _, basis, _, sigma in operands)),
    )


def chi_bounds(residuals, divisor=1):
    magnitude, step = math.sqrt(residuals.chi), residuals.weighted_step
    return (
        two_digits(max(0.0, magnitude - step) ** 2 / divisor),
        two_digits((magnitude + step) ** 2 / divisor),
    )


def check_experiment_row(row, name, value, saved, refined):
    residuals = residuals_for(name, value, refined)
    assert row['file_path'] == f'experiments/{name}.edi', (
        'Each experiment row identifies its own saved input file'
    )
    assert int(row['fit_result.n_data_points']) == residuals.points, (
        'Each bank counts the reflections authored for that experiment'
    )
    reported = Decimal(row['fit_result.chi_square'])
    assert int(saved['_fit_result_bank.n_data_points']) == residuals.points, (
        'The saved fit counts every measured bank, including one with nothing free'
    )
    assert reported == two_digits(float(saved['_fit_result_bank.chi_square'])), (
        'Each experiment CSV reports the chi-square held by its own saved result'
    )
    assert Decimal(saved['_fit_result_bank.prof_wr_expected']) == Decimal(
        row['fit_result.r_exp']
    ), 'Each saved bank carries the same locally counted Rexp as its CSV row'
    lower, upper = chi_bounds(residuals)
    assert lower <= reported <= upper, (
        'Each bank chi-square follows its observations, with only the saved digit rounded'
    )
    check_factors(row, residuals, residuals.points - refined)
    return residuals


def check_pooled_row(point, analysis, figures, n_free):
    pooled = Residuals(
        points=sum(bank.points for bank in figures),
        chi=math.fsum(bank.chi for bank in figures),
        norm=math.fsum(bank.norm for bank in figures),
        difference=math.fsum(bank.difference for bank in figures),
        signal=math.fsum(bank.signal for bank in figures),
        absolute_step=math.fsum(bank.absolute_step for bank in figures),
        weighted_step=math.hypot(*(bank.weighted_step for bank in figures)),
    )
    dof = pooled.points - n_free
    assert int(analysis.find_value('_fit_result.n_data_points')) == pooled.points, (
        'The saved fit counts all measured points, including a bank with nothing free'
    )
    assert int(analysis.find_value('_fit_result.n_free_parameters')) == n_free, (
        'The saved fit counts only the parameters that the independent fits refined'
    )
    assert int(analysis.find_value('_fit_result.degrees_of_freedom')) == dof, (
        'The run subtracts the sum of the free parameter counts from all measured points'
    )
    lower, upper = chi_bounds(pooled, divisor=dof)
    assert lower <= Decimal(point['fit_result.reduced_chi_square']) <= upper, (
        'Reduced chi-square divides the unweighted bank residual sum by total degrees of freedom'
    )
    check_factors(point, pooled, dof)
    assert Decimal(analysis.find_value('_fit_result.prof_wr_expected')) == Decimal(
        point['fit_result.r_exp']
    ), 'The saved pooled Rexp agrees with the independently checked CSV summary'


def check_occupancy(point, name, parameter, refined):
    column = BANKS[name]['phase'] + '.atom_site.Ni.occupancy'
    if not refined:
        assert not parameter.free, 'The fixture leaves the measured bank with nothing free'
        assert parameter.value == pytest.approx(0.47, abs=1e-14, rel=0), (
            'The fixed occupancy keeps its authored value'
        )
        assert column not in point, 'The fixed occupancy is not counted as a refined parameter'
        return '0.47'
    assert float(point[column]) == pytest.approx(parameter.value, abs=1e-14, rel=0), (
        'Each recorded structural value equals the corresponding saved fitted occupancy'
    )
    assert float(point[column + '.uncertainty']) == pytest.approx(
        parameter.uncertainty, abs=1e-14, rel=0
    ), 'Each recorded structural uncertainty belongs to its own saved experiment fit'
    return point[column]


def check_isolated(row, parameter, reference):
    own_row, own = reference
    assert parameter.value == pytest.approx(own.value, abs=1e-14, rel=0), (
        'Independent values match fitting the same crystal alone'
    )
    assert parameter.uncertainty == pytest.approx(own.uncertainty, abs=1e-14, rel=0), (
        'Independent uncertainties match fitting the same crystal alone'
    )
    for field in ('n_data_points', 'r_exp'):
        assert row['fit_result.' + field] == own_row['fit_result.' + field], (
            f'{row["experiment"]} has the same {field} when fitted alone'
        )


def check_independent_record(root, *, failed=(), held=None, isolated=None):
    points = result_rows(root, RESULTS[0])
    banks = result_rows(root, RESULTS[1])
    assert [row['point'] for row in points] == ['fit'], (
        'One independent operation records one aggregate fit row'
    )
    assert [(row['point'], row['experiment']) for row in banks] == [
        ('fit', name) for name in BANKS
    ], 'Each authored experiment has exactly one ordered row attached to the whole fit'
    (point,) = points
    expected_success = 'False' if failed else 'True'
    assert point['fit_result.success'] == expected_success, (
        'The pooled fit succeeds only when every individual fit converges'
    )
    analysis = gemmi.cif.read_string(
        'data_analysis\n' + (root / 'analysis/analysis.edi').read_text(encoding='utf-8')
    ).sole_block()
    table = analysis.find_mmcif_category('_fit_result_bank.')
    saved = {row[0]: dict(zip(table.tags, row, strict=True)) for row in table}
    assert {
        name: row['_fit_result_bank.exit_reason'] for name, row in saved.items() if name != held
    } == {name: 'max_iter' if name in failed else 'done' for name in BANKS if name != held}, (
        'The saved outcomes identify exactly the subfits that did and did not converge'
    )
    assert analysis.find_value('_fit_result.scope') == 'independent', (
        'The saved analysis names the same independent fit as the two result files'
    )
    assert 'shared.atom_site.Ni.occupancy' not in point, (
        'The current point row omits the free occupancy from the earlier joint model'
    )
    model = engine.Project.load(root)
    figures = []
    for row in banks:
        name = row['experiment']
        parameter = occupancy(model, name)
        refined = name != held
        value = check_occupancy(point, name, parameter, refined)
        figures.append(check_experiment_row(row, name, value, saved.get(name, {}), refined))
        if isolated is not None:
            check_isolated(row, parameter, isolated[name])
    check_pooled_row(point, analysis, figures, len(BANKS) - (held is not None))


def test_independent_fit_writes_both_results_and_keeps_them_after_edit(tmp_path, fit_saved):
    root = project_files(tmp_path / 'project')
    fit_saved(root)
    check_independent_record(root)
    prior = record_bytes(root)

    model = engine.Project.load(root)
    parameter = occupancy(model, 'amber')
    assert parameter.value != pytest.approx(0.625, abs=1e-14, rel=0), (
        'The edit witness changes a genuinely fitted occupancy'
    )
    parameter.value = 0.625
    model.save()
    actual = occupancy(engine.Project.load(root), 'amber').value
    assert actual == pytest.approx(0.625, abs=1e-14, rel=0), (
        'Save persists the typed value to the model'
    )
    assert record_bytes(root) == prior, (
        'A saved typed value leaves both fit-history files byte for byte'
    )


def test_independent_fit_replaces_both_joint_tables(tmp_path, fit_saved):
    root = project_files(tmp_path / 'project', mode='joint', shared=True)
    analysis = root / 'analysis/analysis.edi'
    weights = 'loop_\n_joint_fit.experiment_id\n_joint_fit.weight\n'
    weights += ''.join(f'{name} {weight}\n' for name, weight in JOINT_WEIGHTS.items())
    analysis.write_text(analysis.read_text(encoding='utf-8') + weights, encoding='utf-8')
    fit_saved(root, mode='joint')
    (point,) = result_rows(root, RESULTS[0])
    assert 'shared.atom_site.Ni.occupancy' in point, (
        'The real previous joint fit records its shared fitted occupancy'
    )
    assert [row['experiment'] for row in result_rows(root, RESULTS[1])] == list(BANKS), (
        'The previous joint fit writes all experiment rows'
    )
    prior = record_bytes(root)
    # Joint single-crystal fitting needs a shared phase. Switch to one phase per
    # experiment while retaining the genuine prior fit records beside the new model.
    joint = engine.Project.load(root)
    assert [bank.dataset_weight for bank in joint.experiments] == list(JOINT_WEIGHTS.values()), (
        'The earlier Joint fit really used unequal weights'
    )
    assert analysis.read_text(encoding='utf-8').count('_joint_fit.weight') == 1, (
        'The completed Joint fit persists its weight category'
    )
    joint_text = analysis.read_text(encoding='utf-8')
    joint_block = gemmi.cif.read_string('data_analysis\n' + joint_text).sole_block()
    remainder = joint_block.find_mmcif_category('_joint_fit.')
    carried = weights.splitlines()[:3] + [' '.join(row) for row in remainder]
    (root / 'structures/shared.edi').unlink()
    project_files(root)
    analysis.write_text(
        analysis.read_text(encoding='utf-8') + '\n'.join(carried) + '\n', encoding='utf-8'
    )
    independent = engine.Project.load(root)
    assert [bank.dataset_weight for bank in independent.experiments] == list(
        JOINT_WEIGHTS.values()
    ), 'At the next fit the old joint weights are still present and unequal'
    assert record_bytes(root) == prior, (
        'The independent run starts with both genuine joint records'
    )
    fit_saved(root)
    isolated = {}
    for name in BANKS:
        single = project_files(tmp_path / name, mode='single', selected=name)
        fit_saved(single, mode='single')
        (row,) = result_rows(single, RESULTS[1])
        isolated[name] = row, occupancy(engine.Project.load(single), name)
    check_independent_record(root, isolated=isolated)
    current = record_bytes(root)
    assert all(current[name] != prior[name] for name in RESULTS), (
        'The independent run replaces both earlier joint tables'
    )


def test_independent_fit_records_the_run_when_one_bank_reaches_its_limit(tmp_path, fit_saved):
    root = project_files(tmp_path / 'project')
    analysis = root / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text(encoding='utf-8').replace(
            '_minimizer.max_iterations 100', '_minimizer.max_iterations 1'
        ),
        encoding='utf-8',
    )
    for name in BANKS:
        phase = BANKS[name]['phase']
        path = root / 'structures' / f'{phase}.edi'
        # Start two banks at their analytic minima and the third far from its
        # minimum. They share the one-iteration budget, not a stop condition.
        start = 0.95 if name == 'violet' else optimum([name])['value']
        path.write_text(
            path.read_text(encoding='utf-8').replace('.47()', f'{start:.17g}()'), encoding='utf-8'
        )
    fit_saved(root, success=False)
    check_independent_record(root, failed=('violet',))


def test_dry_independent_command_does_not_publish_results(tmp_path):
    root = project_files(tmp_path / 'project')
    before = {
        path.relative_to(root): path.read_bytes() for path in root.rglob('*') if path.is_file()
    }
    command_fit(root, dry=True)
    after = {
        path.relative_to(root): path.read_bytes() for path in root.rglob('*') if path.is_file()
    }
    assert after == before, (
        'A productive dry Independent run writes neither results nor model bytes'
    )


def test_independent_fit_counts_a_measured_bank_with_nothing_free(tmp_path, fit_saved):
    root = project_files(tmp_path / 'project')
    held = root / 'structures' / f'{BANKS["copper"]["phase"]}.edi'
    held.write_text(held.read_text(encoding='utf-8').replace('.47()', '.47'), encoding='utf-8')
    fit_saved(root)
    check_independent_record(root, held='copper')


def test_ordinary_fit_preserves_existing_scan_results(tmp_path):
    root, keys = cases.fit_record_project(tmp_path / 'project', engine, 'single')
    analysis = root / 'analysis/analysis.edi'
    ordinary = analysis.read_text(encoding='utf-8')
    analysis.write_text(
        ordinary.replace('_fitting_mode.type single', '_fitting_mode.type joint'),
        encoding='utf-8',
    )
    cases.declare_series(root, keys, single=True, mode='independent')
    scan = engine.Project.load(root).analysis.fit()
    assert scan.success, 'A real scan completed before the ordinary fit'
    rows = result_rows(root, RESULTS[0])
    assert [Path(row['file_path']).stem for row in rows] == [f'{key}_b5' for key in keys], (
        'The original summary contains the actual scan points in order'
    )
    analysis_dir = root / 'analysis'
    original = {path.name: path.read_bytes() for path in analysis_dir.glob('results*.csv')}

    analysis.write_text(
        analysis.read_text(encoding='utf-8').replace(
            '_fitting_mode.type independent', '_fitting_mode.type single'
        ),
        encoding='utf-8',
    )
    model = engine.Project.load(root)
    assert model.fitting_mode == 'single', 'The ordinary fit leaves the scan declaration in place'
    fit = model.fit()
    assert fit.success, 'The ordinary fit succeeds'
    assert fit.iterations > 0, 'The ordinary fit does real work'
    assert {
        path.name: path.read_bytes() for path in analysis_dir.glob('results*.csv')
    } == original, (
        'An ordinary fit must leave the entire scan record in place without adding its own'
    )
    model.save()
    assert {
        path.name: path.read_bytes() for path in analysis_dir.glob('results*.csv')
    } == original, 'Saving the ordinary fit still preserves all existing scan results'

    analysis.write_text(ordinary, encoding='utf-8')
    model = engine.Project.load(root)
    notice = (
        'The results of the earlier scan in the analysis folder were kept; '
        'this fit did not replace them.'
    )
    with pytest.warns(UserWarning, match=rf'^{re.escape(notice)}$'):
        fit = model.fit()
    assert fit.success, 'The new ordinary fit stands after protecting the finished scan results'
    model.save()
    assert {
        path.name: path.read_bytes() for path in analysis_dir.glob('results*.csv')
    } == original, 'Removing the scan declaration and saving never replaces its results'


@pytest.mark.parametrize('mode', ['single', 'joint', 'independent'])
def test_auto_fit_records_all_stage_iterations(tmp_path, mode):
    root = project_files(
        tmp_path / 'project',
        mode=mode,
        selected='amber' if mode == 'single' else None,
        shared=mode == 'joint',
    )
    project = engine.Project.load(root)
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'The Auto fit keeps its sequence outcome'
    stages = [stage['iterations'] for stage in report['stages'] if stage['iterations']]
    assert len(stages) > 1, 'Multiple stages actually iterate, so the last stage alone is wrong'
    (row,) = result_rows(root, RESULTS[0])
    assert row['point'] == 'fit', 'Auto fit records one completed run'
    assert int(row['fit_result.iterations']) == sum(stages), (
        'Auto fit publishes the iterations of all stages, including preparation'
    )
    names = ['amber'] if mode == 'single' else list(BANKS)
    assert [(row['point'], row['experiment']) for row in result_rows(root, RESULTS[1])] == [
        ('fit', name) for name in names
    ], 'Auto fit publishes the result of every experiment it fitted'
