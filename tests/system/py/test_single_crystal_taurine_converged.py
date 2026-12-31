"""The six-bank taurine example against the sealed converged independent fit."""

import hashlib
import json
import math
import shutil
from pathlib import Path

import numpy as np
import pytest

from tests.fixtures import experiment_blocks
from tests.fixtures.metadata_transition.source_bytes import read_previous
from tests.fixtures.single_crystal.freeze_taurine_converged import extract
from tests.integration.py.test_single_crystal import engine
from tools.testing.project_fixtures import fixture_project

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = ROOT / 'tests/fixtures/single_crystal/example_fits/taurine_converged'
CASE = 'single-crystal-senju-taurine-converged'
BACKEND = 'edi'


def parameter(model, path):
    block, category, *items = path.split('.')
    if category in {'atom_site', 'atom_site_aniso'}:
        structure = model.structures[block]
        rows = structure.atom_sites if category == 'atom_site' else structure.atom_site_aniso
        return getattr(next(a for a in rows if a.id == items[0]), items[1])
    experiment = model.experiments[block]
    if category == 'extinction':
        return getattr(experiment.extinction, items[0])
    return experiment.linked_structure.scale


def test_converged_artifacts_and_parameter_conventions_are_independent():
    record = json.loads((REFERENCE / 'reference.json').read_text())
    for name, digest in record['artifacts'].items():
        assert hashlib.sha256(read_previous(REFERENCE / name)).hexdigest() == digest, (
            'The converged FullProf input, output and stimulus bytes must retain '
            'their sealed hashes'
        )
    parsed = extract(REFERENCE, (REFERENCE / 'original.pcr').read_text())
    for key, value in parsed.items():
        expected = (
            pytest.approx(value, rel=2e-15)
            if key == 'reduced_chi_square_from_printed_rows'
            else value
        )
        assert record[key] == expected, (
            'Every reference value must be recoverable from committed FullProf files'
        )
    assert record['cycle'] == 52, 'The independent output must explicitly converge at cycle 52'
    assert record['n_free'] == 135, (
        'Every one of the independent final parameters must be retained'
    )
    assert record['n_selected'] == 947, 'The comparison must retain FullProf observation selection'
    assert (
        sum(
            p['codeword_coefficient'] == pytest.approx(0.2, rel=0, abs=0)
            for p in record['parameters']
        )
        == 9
    ), 'The six scales and three extinction terms must cross the nonidentity codeword convention'
    original = (REFERENCE / 'original.pcr').read_bytes().splitlines(keepends=True)
    tightened = (REFERENCE / 'input.pcr').read_bytes().splitlines(keepends=True)
    assert [
        i for i, pair in enumerate(zip(original, tightened, strict=True)) if pair[0] != pair[1]
    ] == [10], 'The starting control must change only NCY and Eps on the documented input line'
    assert tightened[10].split()[:2] == [b'200', b'0.01'], (
        'The independent fit must use the authorized cycle and convergence precision settings'
    )


def test_actual_taurine_fit_matches_all_fullprof_parameters_and_uncertainties(tmp_path):  # noqa: PLR0914
    record = json.loads((REFERENCE / 'reference.json').read_text())
    source = (
        fixture_project('sc-neut-tof_taurine-senju')
        if BACKEND == 'edi'
        else ROOT / 'tests/fitting' / CASE / 'project'
    )
    staged = tmp_path / 'project'
    shutil.copytree(source, staged)
    model = engine().Project.load(staged)
    banks = experiment_blocks.patterns(model)
    assert [bank.name for bank in banks] == [f'senju_{i}' for i in range(1, 7)], (
        'The converged fit reaches every independently named SENJU bank in order'
    )
    displacement = {
        'taurine.atom_site.S1.fract_x': 0.005,
        'taurine.atom_site.O1.fract_y': -0.005,
        'taurine.atom_site.N1.fract_z': 0.005,
        'taurine.atom_site.C1.fract_x': -0.005,
    }
    for p in record['parameters']:
        live = parameter(model, p['path'])
        expected = (
            0.0
            if '.atom_site_aniso.' in p['path'] or '.extinction.' in p['path']
            else p['start'] + displacement.get(p['path'], 0.0)
        )
        assert live.value == pytest.approx(expected, rel=0, abs=1e-12), (
            'The example starts with zero beta and extinction values and the four '
            'declared coordinate displacements; other independent starts stay unchanged'
        )
    assert all(
        getattr(experiment.extinction, 'coefficient_' + component).value == 0
        for experiment in banks
        for component in ('11', '22', '33', '12', '13', '23')
    ), 'Every bank must start with all extinction coefficients zero, including fixed slots'
    model._minimizer_chi_square_tolerance = model._minimizer_chi_square_tolerance or 1e-6
    model._minimizer_max_iterations = model._minimizer_max_iterations or 50
    result = model.analysis.fit()
    distances = []
    for p in record['parameters']:
        live = parameter(model, p['path'])
        assert math.isfinite(live.value), 'Every fitted taurine parameter must remain finite'
        assert live.uncertainty is not None, (
            'Every independent fitted parameter must publish an uncertainty'
        )
        assert live.uncertainty > 0, 'Every independent fitted uncertainty must be positive'
        assert abs(live.value - p['value']) <= p['su'], (
            'Every fitted value must agree within one conventional independent '
            'FullProf uncertainty: ' + p['symbol']
        )
        assert live.uncertainty == pytest.approx(p['su'], rel=0.2), (
            'FullProf codeword coefficients must be undone before comparing standard '
            'uncertainties: ' + p['symbol']
        )
        distances.append(abs(live.value - p['value']) / live.uncertainty)
    # The reported claim uses independent FullProf targets, never pinned product values.
    assert max(distances) <= 0.58, (
        'The claimed taurine agreement must hold for all 135 values within 0.58 '
        'product standard uncertainties'
    )
    residual = denominator = 0.0
    n = 0
    model.analysis.calculate()
    for experiment in experiment_blocks.patterns(model):
        observed = np.asarray(experiment.refln.intensity_meas)
        sigma = np.asarray(experiment.refln.intensity_meas_su)
        calculated = np.asarray(experiment.refln.intensity_calc)
        selected = observed > 3 * sigma
        n += int(np.count_nonzero(selected))
        residual += float(
            np.sum(((observed[selected] - calculated[selected]) / sigma[selected]) ** 2)
        )
        denominator += float(np.sum((observed[selected] / sigma[selected]) ** 2))
    assert n == record['n_selected'], (
        'Both engines must fit exactly the same selected observations'
    )
    chi2 = residual / (n - record['n_free'])
    assert result.reduced_chi_square == pytest.approx(chi2, rel=1e-9), (
        'The joint objective must use every selected residual and the N minus p denominator'
    )
    assert chi2 == pytest.approx(record['reduced_chi_square_from_printed_rows'], rel=0.01), (
        'The fitted objective must agree with the independently summed FullProf residual table'
    )
    # Convergence regression pin from the displaced-start CLI fit.
    assert chi2 == pytest.approx(30.27111635, rel=1e-7), (
        'The displaced-start example must retain its documented convergence regression pin '
        'alongside the independent FullProf comparison'
    )
    assert math.sqrt(residual / denominator) == pytest.approx(
        record['rf2w_percent'] / 100, abs=0.001
    ), 'The weighted reflection factor must agree with the converged FullProf summary'
    # The unweighted factor is point-sensitive: compare the exact independent parameter point.
    for p in record['parameters']:
        parameter(model, p['path']).value = p['value']
    model.analysis.calculate()
    reference_difference = reference_observed = 0.0
    for experiment in experiment_blocks.patterns(model):
        observed = np.asarray(experiment.refln.intensity_meas)
        sigma = np.asarray(experiment.refln.intensity_meas_su)
        calculated = np.asarray(experiment.refln.intensity_calc)
        selected = observed > 3 * sigma
        reference_difference += float(np.sum(abs(observed[selected] - calculated[selected])))
        reference_observed += float(np.sum(abs(observed[selected])))
    assert reference_difference / reference_observed == pytest.approx(
        record['rf2_percent'] / 100, abs=0.0005
    ), 'The absolute factor at the FullProf parameter point must match its printed rounding'


def restore_taurine_equalities(tied, components):
    settings = tied / 'analysis/analysis.edi'
    prefix, separator, _ = settings.read_text().partition(
        'loop_\n_parametric_fit_shared.parameter_unique_name'
    )
    assert separator, 'The shipped taurine example declares shared extinction'
    experiment = tied / 'experiments/senju.edi'
    blocks = experiment_blocks.unpack(experiment.read_bytes())
    assert tuple(blocks) == tuple(f'senju_{bank}' for bank in range(1, 7)), (
        'The explicit equality control starts from all six authored SENJU banks'
    )
    aliases, constraints = [], []
    for bank, name in enumerate(blocks, start=1):
        block = blocks[name]
        for component in components:
            alias = f'x{component}_{bank}'
            aliases.append(f'{alias} {name}.extinction.coefficient_{component}')
            if bank != 1:
                constraints.append(f'{alias} "{alias} = x{component}_1"')
                block = block.replace(
                    f'_extinction.coefficient_{component} 0()'.encode(),
                    f'_extinction.coefficient_{component} 0'.encode(),
                )
        blocks[name] = block
    experiment.write_bytes(b'\n'.join(blocks.values()))
    settings.write_text(
        prefix
        + '\nloop_\n_alias.id\n_alias.parameter_unique_name\n'
        + '\n'.join(aliases)
        + '\n\nloop_\n_constraint.id\n_constraint.expression\n'
        + '\n'.join(constraints)
        + '\n'
    )


def test_shared_taurine_matches_the_prior_explicit_equalities(tmp_path):
    source = fixture_project('sc-neut-tof_taurine-senju')
    shared = tmp_path / 'shared'
    tied = tmp_path / 'tied'
    shutil.copytree(source, shared)
    shutil.copytree(source, tied)
    components = ('11', '22', '33')
    restore_taurine_equalities(tied, components)
    actual = engine().Project.load(shared)
    reference = engine().Project.load(tied)
    result = actual.analysis.fit()
    expected = reference.analysis.fit()
    assert result.reduced_chi_square == pytest.approx(expected.reduced_chi_square, rel=1e-7), (
        'Shared extinction reproduces the objective of the explicit equality project'
    )
    actual_banks = experiment_blocks.patterns(actual)
    prior_banks = experiment_blocks.patterns(reference)
    for experimental, prior in zip(actual_banks, prior_banks, strict=True):
        assert experimental.name == prior.name, (
            'Both constraint styles compare the same named SENJU bank'
        )
        for component in components:
            name = 'coefficient_' + component
            shared_value = getattr(experimental.extinction, name)
            prior_value = getattr(prior.extinction, name)
            assert shared_value.value == pytest.approx(prior_value.value, rel=1e-6, abs=1e-10), (
                'Each migrated bank preserves the extinction fitted by the equality constraints',
                experimental.name,
                component,
            )
            assert shared_value.uncertainty == pytest.approx(
                prior_value.uncertainty, rel=1e-6, abs=1e-10
            ), 'Each migrated bank preserves the equality fit uncertainty'
