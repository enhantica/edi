"""Preserve fit values and parameter identities across legacy microstructure migration."""

import hashlib
import json
from pathlib import Path

import edi
import numpy as np
import pytest

from tools.testing.fit_policy import generated_project

FIXTURE = Path(__file__).resolve().parents[2] / 'fixtures/sample_broadening/legacy_fit'
GENERATOR = generated_project(FIXTURE / 'generate.py')
NATIVE_WIDTH = 'broad_lorentz_size'


def _load(tmp_path, case):
    root = tmp_path / case
    GENERATOR['materialize'](root, case)
    return edi.Project.load(root)


def _assert_relations(project):
    for model in project.experiment.microstructure:
        gaussian_size = model.broad_gauss_size
        gaussian_strain = model.broad_gauss_strain
        assert (
            gaussian_strain.user_constrained and gaussian_strain.value == 2 * gaussian_size.value
        ), 'Each phase has its own dependent Gaussian strain and the legacy scale relation'


def _assert_follower_refusal(refusal, case, leader):
    assert case == 'phase-b', 'The representable both-phase legacy project must still load'
    assert [(item.code, item.path) for item in refusal.diagnostics] == [
        ('edi.domain.legacy-follower-width', 'sepd')
    ], 'Loading may refuse only the named legacy follower-width arrangement in this experiment'
    message = refusal.diagnostics[0].message
    for detail in (
        f'_peak.{NATIVE_WIDTH}',
        'first linked structure is disabled',
        f"'{leader}' is enabled",
        'Enable the first link before migration',
        'declare the width per phase',
    ):
        assert detail in message, (
            f'The migration refusal must identify the offending arrangement and remedy: {detail}'
        )


@pytest.mark.parametrize(('case', 'leader'), [('both', 'si'), ('phase-b', 'second')])
def test_legacy_sample_fit_matches_pre_migration_executable(tmp_path, case, leader):
    receipt = json.loads((FIXTURE / 'baseline.json').read_text())
    assert receipt['source'] == GENERATOR['SOURCE'], (
        'Fit identity uses a regression pin issued by the declared pre-migration engine pair'
    )
    expected = receipt['runs'][case]
    assert {
        path: hashlib.sha256(contents).hexdigest()
        for path, contents in GENERATOR['project_files'](case).items()
    } == expected['inputs'], 'The baseline and the migrated fit must use byte-identical input'
    assert set(expected['values']) == {'experiment.peak.broad_lorentz_size'}, (
        'The old executable had exactly one experiment-level size coordinate'
    )
    profile = FIXTURE / 'baseline-profiles.npz'
    assert hashlib.sha256(profile.read_bytes()).hexdigest() == receipt['profile_sha256'], (
        'The retained pattern archive is the exact output from the baseline invocation'
    )
    try:
        project = _load(tmp_path, case)
    except edi.DomainValidationError as refusal:
        _assert_follower_refusal(refusal, case, leader)
        return
    result = project.fit()
    _assert_relations(project)
    identity = f'experiment.microstructure[{leader}].{NATIVE_WIDTH}'
    assert result.converged and set(result.values) == {identity}, (
        'The one old size coordinate follows the first participating phase in fit results'
    )
    assert result.values[identity] == pytest.approx(
        expected['values']['experiment.peak.broad_lorentz_size'], rel=1e-10
    ), 'The fitted size is numerically unchanged across the migration'
    assert result.reduced_chi_square == pytest.approx(expected['reduced_chi_square'], rel=1e-10), (
        'The same least-squares objective is reached across the migration'
    )
    with np.load(profile, allow_pickle=False) as baseline:
        pattern = project.experiment.data
        np.testing.assert_array_equal(
            pattern.axis(),
            baseline[f'{case}_axis'],
            err_msg='The old and migrated fits use the identical measured TOF coordinates',
        )
        expected_curve = baseline[f'{case}_calc']
        relative = np.linalg.norm(pattern.intensity_calc - expected_curve) / np.linalg.norm(
            expected_curve
        )
        assert relative <= 1e-12, 'Every fitted intensity retains the pre-migration regression pin'
    fitted = result.values[identity]
    rows = list(project.experiment.microstructure)
    assert all(getattr(row, NATIVE_WIDTH).value == fitted for row in rows), (
        'The follower retains the fitted size even while its phase is disabled'
    )


def test_dormant_legacy_size_reopens_and_follows_the_remaining_phase(tmp_path):
    project = _load(tmp_path, 'neither')
    assert not project.free_parameters, (
        'A width group with no enabled phase has no free coordinate'
    )
    stored = tmp_path / 'stored'
    project.save_as(stored)
    reopened = edi.Project.load(stored)
    assert reopened.analysis.aliases['size'].parameter_unique_name == (
        'sepd.microstructure.si.broad_lorentz_size'
    ), 'The dormant legacy size alias survives even when neither phase computes'
    analysis = (stored / 'analysis/analysis.edi').read_text()
    assert 'sepd.si.broad_lorentz_size 0.4 0.05' in analysis, (
        'Saving the dormant group retains the renamed fit-result identity and start metadata'
    )
    reopened.experiment.linked_structures['second'].enabled = True
    assert len(reopened.free_parameters) == 1, (
        'Re-enabling only the follower restores the single legacy coordinate'
    )
    del reopened.experiment.linked_structures['si']
    migrated = tmp_path / 'remaining'
    reopened.save_as(migrated)
    remaining = edi.Project.load(migrated)
    assert remaining.analysis.aliases['size'].parameter_unique_name == (
        'sepd.microstructure.second.broad_lorentz_size'
    ), 'Removing the naming phase migrates the saved alias to the remaining linked phase'
    assert (
        'sepd.second.broad_lorentz_size 0.4 0.05'
        in (migrated / 'analysis/analysis.edi').read_text()
    ), 'The saved fit-result identity follows the renamed group on reopening'
