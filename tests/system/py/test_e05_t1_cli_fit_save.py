"""gate 8: the actual CLI fit/save writes independent frozen result values."""

from __future__ import annotations

import json
import math
import shlex
import shutil
import subprocess
import sys
from operator import itemgetter
from pathlib import Path

import edi
import pytest

from conftest import corpus_case_dir
from tests.fixtures.e05_t1.bank_rows import read_banks
from tests.fixtures.e05_t1.iteration_record import (
    check_persisted_iterations,
    cli_environment,
    pin_declared_descent,
    selected_parameter_count,
)
from tests.fixtures.e05_t1.start_bytes import absorption_start_bytes
from tests.fixtures.metadata_transition.source_bytes import previous_content
from tests.fixtures.project_save.agreement import rounded_model_reference
from tests.fixtures.project_save.reference import six_digits

ROOT = Path(__file__).resolve().parents[3]
CASES = json.loads((ROOT / 'tests/fixtures/e05_t1/cli.json').read_text())['cases']
MODEL_COUNTS = {
    row['id']: row
    for row in json.loads((ROOT / 'tests/fixtures/e05_t1/model_counts.json').read_text())['cases']
}
LBCO_START_2 = 'pd-neut-cwl_lbco-hrpt_start-2'
LBCO_MICROSTRUCTURE_FIELDS = (
    'size_mixing',
    'strain_mixing',
    'size_gauss',
    'strain_gauss',
    'size_lorentz',
    'strain_lorentz',
)
SELECTED = [c for c in CASES if c['id'] == LBCO_START_2]


def scalars(path):
    return dict(
        shlex.split(line)
        for line in path.read_text().splitlines()
        if line.startswith('_fit_result.') and len(shlex.split(line)) == 2
    )


@pytest.mark.parametrize('completion', ['reopen', 'undo'])
@pytest.mark.parametrize('case', SELECTED, ids=itemgetter('id'))
def test_cli_fit_save_reopen_and_undo(case, tmp_path, completion):
    run_cli_fit_save_reopen_and_undo(case, tmp_path, completion=completion)


def check_lbco_model_slots(source, model_count):
    external_names = model_count['diffraction_lib_parameter_names']
    assert (
        len(set(external_names))
        == len(external_names)
        == model_count['diffraction_lib_n_parameters']
        == 44
    ), 'LBCO start-2 retains the 44 distinct slots from the pinned diffraction-lib model'
    phase_names = [f'hrpt.microstructure.lbco.{field}' for field in LBCO_MICROSTRUCTURE_FIELDS]
    assert not set(external_names) & set(phase_names), (
        'The LBCO phase slots extend the external model without counting a slot twice'
    )
    assert model_count['parameter_names'] == external_names + phase_names, (
        'The LBCO model count adds exactly the named phase slots to the external model'
    )
    project = edi.Project.load(source)
    experiment = project.experiments['hrpt']
    phase = experiment.microstructure['lbco']
    parameters = [getattr(phase, field) for field in LBCO_MICROSTRUCTURE_FIELDS]
    assert tuple(parameter.name for parameter in parameters) == LBCO_MICROSTRUCTURE_FIELDS, (
        'The saved LBCO model exposes each named phase microstructure parameter'
    )
    experiment_parameters = experiment.parameters
    assert all(parameter in experiment_parameters for parameter in parameters), (
        'All six LBCO phase microstructure parameters belong to the saved HRPT experiment'
    )


def run_cli_fit_save_reopen_and_undo(case, tmp_path, *, completion='reopen'):
    assert completion in {'reopen', 'undo'}, 'A CLI workflow must declare its final user action'
    source = tmp_path / 'project'
    corpus_id = 'lbco-hrpt-s2' if case['mode'] == 'single' else 'ncaf-wish-3bank-s5'
    authority = corpus_case_dir(corpus_id) / 'project'
    shutil.copytree(
        ROOT / case['path'], source, ignore=shutil.ignore_patterns('experiments', 'structures')
    )
    for category in ('experiments', 'structures'):
        expected = {
            p.name: absorption_start_bytes(
                category + '/' + p.name, previous_content(p.read_bytes())
            )
            for p in (ROOT / case['path'] / category).glob('*.edi')
        }
        actual = {
            p.name: absorption_start_bytes(
                category + '/' + p.name, previous_content(p.read_bytes())
            )
            for p in (authority / category).glob('*.edi')
        }
        assert actual == expected, (
            ' gate 8 CLI save oracle uses exactly the pinned corpus data and structures'
        )
        # A default CLI save writes these directories: never link to the shared SDK corpus.
        shutil.copytree(authority / category, source / category)
    authority_before = {
        p.relative_to(authority): p.read_bytes() for p in authority.rglob('*') if p.is_file()
    }
    analysis = source / 'analysis/analysis.edi'
    pin_declared_descent(analysis, case['record']['descent'])
    if case['id'] == LBCO_START_2:
        text = analysis.read_text()
        assert not any(
            row.startswith('_minimizer.chi_square_tolerance ') for row in text.splitlines()
        ), 'The frozen LBCO fixture must own its historical tolerance on the private copy'
        analysis.write_text(text + '\n_minimizer.chi_square_tolerance 1e-6\n')
    run = subprocess.run(
        [
            sys.executable,
            '-m',
            'edi',
            'fit',
            str(source),
            '--report',
            'machine',
            '--verbosity',
            'full',
        ],
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
        env=cli_environment(),
    )
    assert run.returncode == 0, (
        ' gate 8 independent CLI fit-and-save succeeds on its registered project'
    )
    actual = scalars(source / 'analysis/analysis.edi')
    assert '_fit_result.iterations' in actual, (
        ' gate 8 CLI default save writes the persisted fit-result category'
    )
    reference = case['record']
    fit_output = dict(line.split('=', 1) for line in run.stdout.splitlines() if '=' in line)
    for key in ('rwp', 'reduced_chi_square'):
        assert math.isclose(
            float(fit_output[key]), float(reference[key]), rel_tol=5e-9, abs_tol=5e-10
        ), 'Full-precision CLI fit metrics retain the independent fixture before save adoption'
    check_persisted_iterations(actual, fit_output)
    reference = rounded_model_reference(edi, source, reference)
    for field, record in [
        ('reduced_chi_square', 'reduced_chi_square'),
        ('prof_wr_factor', 'rwp'),
        ('n_data_points', 'n_points_fitted'),
        ('n_free_parameters', 'n_free'),
    ]:
        assert math.isclose(
            float(actual['_fit_result.' + field]),
            six_digits(float(reference[record])),
            rel_tol=5e-9,
            abs_tol=5e-10,
        ), 'Saved fit metrics follow independent residual sums from the rounded written model'
    assert float(actual['_fit_result.fitting_time']) > 0, (
        ' gate 8 fit duration is present positive seconds and never a frozen expectation'
    )
    assert actual['_fit_result.success'].lower() == reference['converged'], (
        ' gate 8 saved success matches CLI convergence'
    )
    assert actual['_fit_result.result_kind'] == 'deterministic', (
        ' gate 8 saved least-squares kind uses diffraction-lib vocabulary'
    )
    model_count = MODEL_COUNTS[case['id']]
    if case['id'] == LBCO_START_2:
        check_lbco_model_slots(source, model_count)
    check_projection(actual, reference, selected_parameter_count(model_count))
    if case['mode'] == 'joint':
        check_banks(source / 'analysis/analysis.edi', reference, saved=True)
    assert actual.get('_fit_result.descent') == reference['descent'], (
        ' gate 8 actual CLI save binds the producing minimizer to the result'
    )
    if completion == 'reopen':
        reopened = edi.Project.load(source)
        reopened.descent = 'fast_descent' if reference['descent'] != 'fast_descent' else 'ladder'
        saved = tmp_path / 'reopened'
        reopened.save_as(saved)
        assert scalars(saved / 'analysis/analysis.edi') == actual, (
            ' gate 8 reopening and saving restore all result metadata'
        )
        if case['mode'] == 'joint':
            check_banks(saved / 'analysis/analysis.edi', reference, saved=True)
    else:
        undo = subprocess.run(
            [sys.executable, '-m', 'edi', 'undo', str(source), '--report', 'machine'],
            capture_output=True,
            text=True,
            check=False,
            timeout=10,
            env=cli_environment(),
        )
        assert undo.returncode == 0, ' gate 8 the CLI Undo path accepts the persisted fit start'
        assert not scalars(source / 'analysis/analysis.edi'), (
            ' gate 8 Undo clears the saved last-fit category'
        )

    assert {
        p.relative_to(authority): p.read_bytes() for p in authority.rglob('*') if p.is_file()
    } == authority_before, ' gate 8 fit/save/reopen/Undo leave the shared corpus byte-identical'


def check_projection(actual, reference, parameter_count):
    required = {
        'success',
        'message',
        'iterations',
        'fitting_time',
        'reduced_chi_square',
        'result_kind',
        'objective_name',
        'objective_value',
        'n_data_points',
        'n_parameters',
        'n_free_parameters',
        'degrees_of_freedom',
        'covariance_available',
        'exit_reason',
        'prof_wr_factor',
        'prof_r_factor',
        'prof_wr_expected',
        'prof_cr_factor',
        'prof_cwr_factor',
        'profile_function',
        'background_function',
    }
    assert required <= {key.removeprefix('_fit_result.') for key in actual}, (
        ' gate 8 fit-and-save includes every computable diffraction-lib field'
    )
    unsupported = {
        'correlation_available',
        'number_restraints',
        'number_constraints',
        'shift_over_su_max',
        'shift_over_su_mean',
        'r_factor_all',
        'wr_factor_all',
        'r_factor_gt',
        'wr_factor_gt',
    }
    assert not unsupported & {key.removeprefix('_fit_result.') for key in actual}, (
        ' gate 8 unsupported single-crystal metrics are omitted'
    )
    for field in ('prof_r_factor', 'prof_wr_expected', 'prof_cr_factor', 'prof_cwr_factor'):
        value = float(actual['_fit_result.' + field])
        assert math.isfinite(value), 'The extended powder projection contains finite metrics'
        assert value >= 0, 'The extended powder projection contains nonnegative metrics'
        metric = {
            'prof_r_factor': 'rp',
            'prof_wr_expected': 'rexp',
            'prof_cr_factor': 'crp',
            'prof_cwr_factor': 'cwrp',
        }[field]
        assert math.isclose(value, six_digits(reference[metric]), rel_tol=5e-9, abs_tol=5e-10), (
            'Every saved powder factor equals independent residual sums '
            'of the written rounded model'
        )
    assert math.isclose(
        float(actual['_fit_result.prof_wr_expected']),
        six_digits(float(reference['rwp']) / math.sqrt(float(reference['reduced_chi_square']))),
        rel_tol=5e-9,
        abs_tol=5e-10,
    ), 'Expected R must retain the independent Rwp and reduced-chi-square identity'
    dof = max(int(reference['n_points_fitted']) - int(reference['n_free']), 0)
    assert int(actual['_fit_result.degrees_of_freedom']) == dof, (
        ' gate 8 degrees of freedom uses fitted data minus CLI free parameters'
    )
    assert actual['_fit_result.objective_name'] == 'chi_square', (
        ' gate 8 objective identity matches diffraction-lib least-squares projection'
    )
    assert math.isclose(
        float(actual['_fit_result.objective_value']),
        six_digits(float(reference['reduced_chi_square']) * dof),
        rel_tol=5e-9,
        abs_tol=5e-10,
    ), ' gate 8 objective is unreduced chi-square rather than reduced chi-square'
    assert int(actual['_fit_result.n_parameters']) == parameter_count, (
        ' gate 8 parameter count uses independent selected-model semantics'
    )
    for field in ('profile_function', 'background_function', 'message', 'exit_reason'):
        assert actual['_fit_result.' + field] not in {'', '?', '.'}, (
            ' gate 8 computed function and stop metadata have real values'
        )


def check_banks(path, reference, *, saved=False):
    # : compare declared metrics, never numerical membership in a row.
    banks = read_banks(path)
    names = {key[5:-4] for key in reference if key.startswith('bank.') and key.endswith('.rwp')}
    identities = [row['_fit_result_bank.experiment_id'] for row in banks]
    assert len(identities) == len(names), (
        ' gate 8 persisted bank identities cover exactly the CLI banks without duplicates'
    )
    assert set(identities) == names, (
        ' gate 8 bank identities equal exactly the independent CLI set'
    )
    for row in banks:
        name = row['_fit_result_bank.experiment_id']
        for metric, column in (('rwp', 'prof_wr_factor'), ('chi_square', 'chi_square')):
            assert math.isclose(
                float(row['_fit_result_bank.' + column]),
                six_digits(float(reference['bank.' + name + '.' + metric]))
                if saved
                else float(reference['bank.' + name + '.' + metric]),
                rel_tol=5e-9,
                abs_tol=5e-10,
            ), ' gate 8 each named bank metric retains its own independent CLI value'
        check_extended_bank_metrics(row, reference, saved=saved)
        assert int(row['_fit_result_bank.n_data_points']) == int(
            reference['bank.' + name + '.n_points']
        ), ' gate 8 each bank retains its exact independently fitted point count'


def check_extended_bank_metrics(row, reference, *, saved=False):
    name = row['_fit_result_bank.experiment_id']
    for metric, column in (
        ('rp', 'prof_r_factor'),
        ('rexp', 'prof_wr_expected'),
        ('crp', 'prof_cr_factor'),
        ('cwrp', 'prof_cwr_factor'),
    ):
        value = float(row['_fit_result_bank.' + column])
        assert math.isfinite(value), 'A persisted bank metric must be finite'
        assert value >= 0, 'A persisted bank metric must be nonnegative'
        key = 'bank.' + name + '.' + metric
        if key in reference:
            assert math.isclose(
                value,
                six_digits(float(reference[key])) if saved else float(reference[key]),
                rel_tol=5e-9,
                abs_tol=5e-10,
            ), 'Each new bank metric must retain its independently planted value'
        elif metric == 'rexp':
            expected = float(reference['bank.' + name + '.rwp']) * math.sqrt(
                (int(reference['bank.' + name + '.n_points']) - int(reference['n_free']))
                / float(reference['bank.' + name + '.chi_square'])
            )
            assert math.isclose(
                value, six_digits(expected) if saved else expected, rel_tol=5e-9, abs_tol=5e-10
            ), 'Each expected R must agree with its bank Rwp, raw chi square and N minus P'
