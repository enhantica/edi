# SPDX-License-Identifier: BSD-3-Clause
"""Initial calibration and independent instrument exchange."""

import re

import edi
import pytest

from tests.fixtures import calibration_transitions as proof
from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_source_banks as banks


@pytest.mark.parametrize('surface', ['python', 'cli'])
@pytest.mark.parametrize('suffix', ['irf', 'cif'])
def test_crossover_export_keeps_or_names_thermal_offset(tmp_path, surface, suffix):
    fields = native.CROSSOVER | dict.fromkeys([native.QUADRATIC, *native.TOF_RATES], 0)
    project = native.make_project(
        native.cif_text(fields | native.sample_terms(True), {}), tof=True
    )
    folder = tmp_path / 'calibrated'
    project.save_as(folder)
    export = tmp_path / f'instrument.{suffix}'
    if surface == 'cli':
        result = proof.cli('instrument', 'save', folder, 'bank', export)
        accepted, diagnostic = result.returncode == 0, result.stderr
    else:
        try:
            project.experiment.save_instrument_file(str(export))
            accepted, diagnostic = True, ''
        except native.ERRORS as error:
            accepted, diagnostic = False, str(error)
    if not accepted and suffix == 'irf':
        assert re.search(r'(?i)thermal.offset|Zerot', diagnostic), (
            f'FullProf must name the thermal offset it cannot represent: {diagnostic}'
        )
        assert not export.exists(), 'Refusal leaves no apparently valid exchange file.'
        return
    assert accepted, f'The calibrated crossover must export to {suffix}: {diagnostic}'
    receiver = native.make_project(
        native.cif_text(fields | native.sample_terms(True) | {proof.THERMAL: 0}, {}),
        tof=True,
        grid=native.default_grid(tof=True),
    )
    receiver.experiment.load_instrument_file(str(export))
    saved = tmp_path / 'readback'
    receiver.save_as(saved)
    proof.assert_values(proof.native_block(saved, 'bank'), fields)


@pytest.mark.parametrize('surface', ['python', 'cli'])
def test_initial_instrument_load_and_no_replacement(tmp_path, surface):
    sources = []
    for index, spelling in enumerate(('irf-cw-preserves-receiver-shifts', 'cif-cw-displacement')):
        case = next(case for case in banks.CASES if case.name == spelling)
        directory = tmp_path / str(index)
        directory.mkdir()
        path = banks.source_path(directory, case)
        path.write_text(case.text)
        sources.append(path)
    project = native.make_project(
        native.cif_text(native.CW_LAW, {}), tof=False, grid=native.default_grid(tof=False)
    )
    folder = tmp_path / surface
    if surface == 'cli':
        project.save_as(folder)
        first = proof.cli('instrument', 'load', folder, 'bank', sources[0])
        assert first.returncode == 0, f'CLI must load the first instrument: {first.stderr}'
        project = edi.Project.load(folder)
    else:
        project.experiment.load_instrument_file(str(sources[0]))
    bank = project.experiment
    assert bank.instrument_locked, f'{surface} must lock the loaded instrument.'
    bank.instrument_locked = False
    held_file = bank.instrument_file
    width = bank.peak.broad_gauss_w.value
    if surface == 'cli':
        project.save_as(folder)
        repeat = proof.cli('instrument', 'load', folder, 'bank', sources[1])
        assert repeat.returncode != 0, 'CLI must refuse a second instrument after Unlock.'
        assert 'new experiment' in repeat.stderr, f'CLI must explain the refusal: {repeat.stderr}'
        bank = edi.Project.load(folder).experiment
    else:
        with pytest.raises(native.ERRORS, match='new experiment'):
            bank.load_instrument_file(str(sources[1]))
    assert bank.instrument_file == held_file, f'{surface} must keep the original instrument file.'
    assert not bank.instrument_locked, f'{surface} must preserve the unlocked state.'
    assert bank.peak.broad_gauss_w.value == pytest.approx(width), (
        f'{surface} must preserve the original width.'
    )


def test_python_initial_and_replaced_observations_roundtrip(tmp_path):
    project = native.make_project(
        native.cif_text(native.CW_LAW, {}), tof=False, grid=native.default_grid(tof=False)
    )
    bank = project.experiment
    original = edi.PdCwlData(
        two_theta=[58.0, 59.0, 60.0],
        intensity_meas=[70.0, 72.0, 69.0],
        intensity_meas_su=[1.0, 1.0, 1.0],
    )
    replacement = edi.PdCwlData(
        two_theta=[63.0, 64.0, 65.0],
        intensity_meas=[23.0, 29.0, 19.0],
        intensity_meas_su=[2.0, 2.0, 2.0],
    )
    wavelength = bank.instrument.setup_wavelength.value
    for label, observations in (('initial', original), ('replacement', replacement)):
        bank.data = observations
        folder = tmp_path / label
        project.save_as(folder)
        reopened = edi.Project.load(folder).experiment
        assert list(reopened.data.two_theta) == list(observations.two_theta), (
            f'Reopen the {label} measured axis'
        )
        assert list(reopened.data.intensity_meas) == list(observations.intensity_meas), (
            f'Save and reopen preserve the measured counts for the {label} observations'
        )
        assert list(reopened.data.intensity_meas_su) == list(observations.intensity_meas_su), (
            f'Reopen the {label} standard uncertainties'
        )
        assert reopened.instrument.setup_wavelength.value == pytest.approx(wavelength), (
            f'The {label} observations keep the instrument wavelength'
        )


def test_python_native_experiment_import_does_not_transfer_project_calibration_links(tmp_path):
    folder = tmp_path / 'standard'
    proof.save_linked_standard(folder)
    assert len(edi.Project.load(folder)._constraints) == 1, (
        'Whole-project reopen retains the authored calibration relation.'
    )
    receiver = edi.Project(name='sample')
    receiver.structures.add_from_cif_str(native.PHASE)
    receiver.experiments.add_from_edi_path(folder / 'experiments' / 'bank.edi')
    assert 'bank' in receiver.experiments, 'Ordinary native experiment import remains available.'
    assert len(receiver._constraints) == 0 and len(receiver._aliases) == 0, (
        'Experiment-only import does not offer transfer of the standard project calibration links.'
    )
