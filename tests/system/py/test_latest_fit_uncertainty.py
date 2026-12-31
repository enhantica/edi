"""Latest-fit uncertainties and undo, using a small rational polynomial model."""

import csv
import importlib
import math
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from conftest import corpus_case_dir
from tests.fixtures.saved_spelling.reference import saved_pair
from tests.integration.py.test_anisotropic_adps import loop_rows

ROOT = Path(__file__).resolve().parents[3]
ENGINE = importlib.import_module('edi')


def local_cli():
    return [sys.executable, '-m', 'edi']


def vehicle(root, mode):
    source = corpus_case_dir('constraint-covariance') / 'project'
    shutil.copytree(source, root)
    bank = root / 'experiments/bank.edi'
    measured = bank.read_text().split('_data.intensity_meas_su\n', 1)[1]
    observations = [
        tuple(map(float, line.split()[:2])) for line in measured.splitlines() if line.strip()
    ]
    if mode == 'multiphase':
        structure = root / 'structures/phase.edi'
        (root / 'structures/other.edi').write_text(
            structure.read_text().replace('data_phase', 'data_other')
        )
        bank.write_text(bank.read_text().replace('phase 0\n', 'phase 0\nother 0\n'))
    analysis = root / 'analysis/analysis.edi'
    text = analysis.read_text()
    if mode == 'joint':
        bank = root / 'experiments/bank.edi'
        (root / 'experiments/other.edi').write_text(
            bank.read_text().replace('data_bank', 'data_other')
        )
        text = text.replace('_fitting_mode.type single', '_fitting_mode.type joint')
        text += '\nloop_\n_joint_fit.experiment_id\n_joint_fit.weight\nbank 1\nother 1\n'
    if mode in {'sequential', 'independent'}:
        text = text.replace('_fitting_mode.type single', f'_fitting_mode.type {mode}')
        text += '\n_sequential_fit.data_dir experiments/scan\n_sequential_fit.file_pattern *.dat\n'
        folder = root / 'experiments/scan'
        folder.mkdir()
        for index in range(2):
            (folder / f'{index}.dat').write_text(
                'XYDATA\n' + ''.join(f'{x:.17g} {y:.17g} 1\n' for x, y in observations)
            )
    analysis.write_text(text)
    return ENGINE.Project.load(root)


def bank_experiment(project):
    return next(experiment for experiment in project.experiments if experiment.name == 'bank')


def assert_file_uncertainties(directory):
    for path in (directory / 'structures').glob('*.edi'):
        atoms = loop_rows(path.read_text(), '_atom_site')
        assert all('(' not in row['_atom_site.adp_iso'] for row in atoms), (
            'Fixed independent ADPs must be written bare without a disk uncertainty'
        )
    # The authored constraint c = a - b names bank.background.3.coef only.
    coefficients = loop_rows((directory / 'experiments/bank.edi').read_text(), '_background')
    assert '(' in coefficients[2]['_background.coef'], (
        'The authored constrained dependent must keep its propagated uncertainty as v(su) on disk'
    )


def assert_loaded_dependents(project, loaded):
    before = bank_experiment(project)
    after = bank_experiment(loaded)
    actual = after.background_terms[2].coef
    assert not actual.free, 'A saved dependent bracket must not become a free flag'
    original = before.background_terms[2].coef
    # The opened project may work the uncertainty out again from the rounded numbers of the file,
    # so both are compared at the two digits a file holds. One digit would take 0.52 for 0.59.
    _, expected = saved_pair(original.value, original.uncertainty, 'iucr_99')
    _, reopened = saved_pair(actual.value, actual.uncertainty, 'iucr_99')
    assert reopened == pytest.approx(expected, rel=5e-6), (
        'A dependent uncertainty is the same after reopening, to the two digits a file holds'
    )


def assert_no_su(project, *, reloaded=False):
    fixed = project.structures[0].atom_sites[0].adp_iso
    if reloaded:
        # A bare fixed value states no uncertainty (ADR-0152).
        assert fixed.uncertainty is None, 'A bare fixed value must reload without an uncertainty'
    else:
        assert fixed.uncertainty is None, (
            'The latest fit must clear an unrelated fixed parameter s.u. in memory'
        )
    parameters = bank_experiment(project).background_terms
    assert parameters[2].coef.uncertainty is not None, (
        'A constrained dependent must retain the uncertainty propagated from the current fit'
    )
    assert math.isfinite(parameters[2].coef.uncertainty), 'A propagated uncertainty must be finite'


def scan_rows(root):
    with (root / 'analysis/results.csv').open(newline='') as stream:
        return list(csv.DictReader(stream))


def assert_scan_uncertainty(project, root, destination):
    assert project.structures[0].atom_sites[0].adp_iso.uncertainty == pytest.approx(
        8.75, rel=0, abs=0
    ), 'The scan preserves the caller template uncertainty'
    rows = scan_rows(root)
    assert len(rows) == 2, 'Both measured points publish individual fit records'
    free_su = next(name for name in rows[0] if name.endswith('background.1.coef.uncertainty'))
    assert all(float(row[free_su]) > 0 for row in rows), (
        'The per-point results publish a positive uncertainty for each free coefficient'
    )
    assert all('adp_iso' not in key for key in rows[0]), (
        'An unrelated fixed parameter never acquires a fitted result column'
    )
    project.save_as(destination)
    structure = next((destination / 'structures').glob('*.edi')).read_text()
    assert '8.75' not in structure, 'The writer serializes a fixed independent template value bare'


@pytest.mark.parametrize('mode', ['single', 'joint', 'multiphase', 'sequential', 'independent'])
def test_every_fit_path_clears_fixed_su_and_keeps_dependent_su(tmp_path, mode):
    project = vehicle(tmp_path / 'input', mode)
    project.structures[0].atom_sites[0].adp_iso.uncertainty = 8.75
    project.analysis.fit()
    if mode in {'sequential', 'independent'}:
        assert_scan_uncertainty(project, tmp_path / 'input', tmp_path / 'saved')
        return
    assert_no_su(project)
    project.save_as(tmp_path / 'saved')
    assert_file_uncertainties(tmp_path / 'saved')
    reopened = ENGINE.Project.load(tmp_path / 'saved')
    assert_no_su(reopened, reloaded=True)
    assert_loaded_dependents(project, reopened)
    structure = next((tmp_path / 'saved/structures').glob('*.edi')).read_text()
    assert '8.75' not in structure, (
        'Saved fixed parameters must not retain their stale uncertainty'
    )


@pytest.mark.parametrize('mode', ['single', 'joint', 'multiphase', 'sequential', 'independent'])
def test_unchecking_free_then_fitting_clears_su_and_undo_restores_it(tmp_path, mode):
    project = vehicle(tmp_path / 'input', mode)
    parameter = bank_experiment(project).background_terms[0].coef
    if mode in {'sequential', 'independent'}:
        parameter.uncertainty = 0.125
        project.analysis.fit()
        assert parameter.uncertainty == pytest.approx(0.125, rel=0, abs=0), (
            'The first scan preserves the prior template s.u.'
        )
        first = scan_rows(tmp_path / 'input')
        free_su = next(name for name in first[0] if name.endswith('background.1.coef.uncertainty'))
        assert len(first) == 2, 'The prior scan fits both measured points'
        assert all(float(row[free_su]) > 0 for row in first), (
            'The prior generation reports the free coefficient uncertainty for each point'
        )
        parameter.free = False
        fixed_template_su = parameter.uncertainty
        for ledger in (tmp_path / 'input/analysis').glob('*.csv'):
            ledger.unlink()
        project.analysis.fit()
        fixed = scan_rows(tmp_path / 'input')
        assert len(fixed) == len(first), 'The new free set still fits every scan point'
        assert free_su not in fixed[0], 'The fixed coefficient loses its fitted uncertainty column'
        assert parameter.uncertainty == fixed_template_su, (
            'The new scan preserves the fixed template s.u.'
        )
        return
    project.analysis.fit()
    before = parameter.uncertainty
    dependent_before = bank_experiment(project).background_terms[2].coef.uncertainty
    assert dependent_before is not None and dependent_before > 0, (
        'The prior fit must supply a nonzero propagated dependent uncertainty'
    )
    assert before is not None, 'The first fit must supply an uncertainty'
    assert before > 0, 'The first fit must supply a nonzero uncertainty'
    parameter.free = False
    project.analysis.fit()
    assert parameter.uncertainty is None, (
        'The next fit must clear an uncertainty after free is unchecked'
    )
    project.save_as(tmp_path / 'saved')
    reloaded = ENGINE.Project.load(tmp_path / 'saved')
    assert bank_experiment(reloaded).background_terms[0].coef.uncertainty is None, (
        'A cleared fixed uncertainty must reload as none'
    )
    # Before: CLI undo saved the fixed s.u. and expected a reload to recover it.
    # After: fixed independent values serialize bare; inspect the restored live memory.
    undo = getattr(reloaded, '_undo_fit', None)
    assert callable(undo), 'The public model must expose its existing in-memory fit undo'
    undo()
    restored = bank_experiment(reloaded).background_terms[0].coef
    assert not restored.free, 'Undo must retain the fixed independent parameter state'
    assert restored.uncertainty == pytest.approx(before, rel=5e-6), (
        'Fit undo must restore the cleared fixed uncertainty in memory'
    )
    assert bank_experiment(reloaded).background_terms[2].coef.uncertainty == pytest.approx(
        dependent_before, rel=5e-6
    ), 'Undo must restore the prior propagated dependent uncertainty before it is saved as v(su)'
    reloaded.save_as(tmp_path / 'undone')
    copied = ENGINE.Project.load(tmp_path / 'undone')
    assert bank_experiment(copied).background_terms[0].coef.uncertainty is None, (
        'Saving after undo must write a fixed independent value bare, omitting its live s.u.'
    )
    assert_file_uncertainties(tmp_path / 'undone')
    assert_loaded_dependents(reloaded, copied)
    # The save writes into the live project too, so the two above may agree on a wrong number.
    undone = bank_experiment(copied).background_terms[2].coef
    assert saved_pair(undone.value, undone.uncertainty, 'iucr_99')[1] == pytest.approx(
        saved_pair(undone.value, dependent_before, 'iucr_99')[1], rel=5e-6
    ), 'Saving after undo must keep the dependent uncertainty from before the undone fit'


def test_cli_fit_clears_fixed_uncertainty_on_disk(tmp_path):
    project = vehicle(tmp_path / 'input', 'single')
    project.structures[0].atom_sites[0].adp_iso.uncertainty = 8.75
    project.save_as(tmp_path / 'cli')
    assert (
        ENGINE.Project.load(tmp_path / 'cli').structures[0].atom_sites[0].adp_iso.uncertainty
        is None
    ), 'The CLI input must already write a fixed independent value bare under the file contract'
    result = subprocess.run(
        [*local_cli(), 'fit', str(tmp_path / 'cli')],
        capture_output=True,
        text=True,
        timeout=15,
        check=False,
    )
    assert result.returncode == 0, 'The CLI must execute the same declared polynomial fit'
    assert_no_su(ENGINE.Project.load(tmp_path / 'cli'), reloaded=True)
    assert_file_uncertainties(tmp_path / 'cli')
