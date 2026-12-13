# SPDX-License-Identifier: BSD-3-Clause
"""Initial calibration and independent instrument exchange."""

import re
from pathlib import Path

import edi
import pytest

from tests.fixtures import calibration_transitions as proof
from tests.fixtures import instrument_cif_source as native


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
def test_second_instrument_load_replaces_the_first_file(tmp_path, surface):
    first_source = proof.write_cw_irf(tmp_path / 'first.irf')
    replacement = proof.write_cw_irf(tmp_path / 'replacement.irf', replacement=True)
    project = native.make_project(
        native.cif_text(native.CW_LAW, {}), tof=False, grid=native.default_grid(tof=False)
    )
    folder = tmp_path / surface
    if surface == 'cli':
        project.save_as(folder)
        first = proof.cli('instrument', 'load', folder, 'bank', first_source)
        assert first.returncode == 0, f'CLI must load the first instrument: {first.stderr}'
        project = edi.Project.load(folder)
    else:
        project.experiment.load_instrument_file(str(first_source))
    bank = project.experiment
    assert bank.instrument_file == first_source.name, (
        f'{surface} must record the first instrument source.'
    )
    assert not bank.instrument_profile.broad_gauss_w.free, (
        f'{surface} must load the first Gaussian width fixed.'
    )
    bank.data = edi.PdCwlData(**proof.CW_OBSERVATIONS)
    if surface == 'cli':
        project.save_as(folder)
        repeat = proof.cli('instrument', 'load', folder, 'bank', replacement)
        assert repeat.returncode == 0, f'CLI must replace the first instrument: {repeat.stderr}'
        bank = edi.Project.load(folder).experiment
    else:
        bank.load_instrument_file(str(replacement))
    proof.assert_replacement_instrument(bank, replacement)
    proof.assert_cw_observations(bank)


@pytest.mark.parametrize('relation', ['constraint-target', 'constraint-source', 'shared'])
@pytest.mark.parametrize('effect', ['retain', 'remove'])
def test_instrument_replacement_checks_live_relations(tmp_path, relation, effect):
    text = native.cif_text(native.CW_LAW | native.sample_terms(False), {})
    project = native.make_project(text, tof=False, grid=native.default_grid(tof=False))
    bank = project.experiment
    bank.data = edi.PdCwlData(**proof.CW_OBSERVATIONS)
    term = 'broad_gauss_w' if effect == 'retain' else 'broad_lorentz_z'
    if relation.startswith('constraint'):
        project.analysis.aliases.create(
            id='file_width', param=getattr(bank.instrument_profile, term)
        )
        project.analysis.aliases.create(
            id='sample_width', param=bank.microstructure['phase'].size_gauss
        )
        target, input_alias = ('file_width', 'sample_width')
        if relation == 'constraint-source':
            target, input_alias = input_alias, target
        project.analysis.constraints.create(
            id='width_rule', expression=f'{target} = {input_alias} + 0.006'
        )
        diagnostic = r'(?is)constraint.*width_rule'
    else:
        peer = edi.ExperimentFactory.from_cif_str(text)
        peer.name = 'peer'
        project.experiments.add(peer)
        peer.data = edi.PdCwlData(**proof.CW_OBSERVATIONS)
        project.analysis.fitting_mode = 'joint'
        getattr(bank.instrument_profile, term).shared = True
        assert getattr(peer.instrument_profile, term).shared, (
            'The fixture must share the term across both banks'
        )
        diagnostic = rf'(?is)shared.*{term}'

    before = tmp_path / 'before'
    project.save_as(before)
    if relation == 'shared':
        shared = proof.native_block(before, 'bank')
        assert shared.find_value(f'_instrument_profile.{term}') is not None, (
            'The receiving experiment must persist the Shared value as an instrument field'
        )
        analysis = (before / 'analysis/analysis.edi').read_text()
        assert f'bank.instrument_profile.{term}' in analysis.splitlines(), (
            'The persisted Shared group must name the canonical instrument parameter'
        )
    project = edi.Project.load(before)
    if effect == 'retain':
        check_replacement_preserves_relations(project, tmp_path, before)
    else:
        check_removal_refuses_atomically(project, term, diagnostic, before)


def check_replacement_preserves_relations(project, tmp_path, before):
    bank = project.experiments['bank']
    source = proof.write_cw_irf(tmp_path / 'replacement.irf', replacement=True)
    bank.load_instrument_file(str(source))
    assert bank.instrument_file == source.name, 'A retained relation allows the new source.'
    assert not bank.instrument_profile.broad_gauss_w.free, (
        'The replacement must keep the retained Gaussian width fixed.'
    )
    proof.assert_cw_observations(bank)
    after = tmp_path / 'retained'
    project.save_as(after)
    original_relations = (before / 'analysis/analysis.edi').read_bytes()
    assert (after / 'analysis/analysis.edi').read_bytes() == original_relations, (
        'Replacing a retained term must preserve every saved relation.'
    )


def check_removal_refuses_atomically(project, term, diagnostic, before):
    bank = project.experiments['bank']
    calibration = getattr(bank.instrument_profile, term)
    original_calibration = calibration.value, calibration.free
    source = (
        Path(__file__).resolve().parents[2]
        / 'fixtures/instrument_resolution/fullprof/cw-4/lab6.irf'
    )
    with pytest.raises(native.ERRORS, match=diagnostic) as refusal:
        bank.load_instrument_file(str(source))
    assert term in str(refusal.value), 'The refusal must identify the instrument term in conflict'
    assert not bank.instrument_file, 'The refused replacement must leave provenance untouched.'
    retained = getattr(bank.instrument_profile, term)
    assert (retained.value, retained.free) == original_calibration, (
        'The refused replacement must preserve the live relation parameter and its Free flag.'
    )
    proof.assert_cw_observations(bank)

    after = before.parent / 'after'
    project.save_as(after)
    for group in ('structures', 'experiments', 'analysis'):
        expected = {
            path.relative_to(before): path.read_bytes() for path in (before / group).glob('*.edi')
        }
        actual = {
            path.relative_to(after): path.read_bytes() for path in (after / group).glob('*.edi')
        }
        assert actual == expected, (
            f'The refusal must preserve the project {group}, including every saved relation'
        )


@pytest.mark.parametrize(
    'recipient', ['bank', 'bank.2'], ids=['unrelated-short-name', 'constrained-dotted-name']
)
def test_instrument_replacement_checks_the_exact_constraint_owner(tmp_path, recipient):
    text = native.cif_text(native.CW_LAW | native.sample_terms(False), {})
    project = native.make_project(text, tof=False, grid=native.default_grid(tof=False))
    bank = project.experiment
    dotted_bank = edi.ExperimentFactory.from_cif_str(text)
    dotted_bank.name = 'bank.2'
    project.experiments.add(dotted_bank)
    for experiment in (bank, dotted_bank):
        experiment.data = edi.PdCwlData(**proof.CW_OBSERVATIONS)

    source = proof.write_cw_irf(tmp_path / 'replacement.irf', replacement=True)
    removal = (
        Path(__file__).resolve().parents[2]
        / 'fixtures/instrument_resolution/fullprof/cw-4/lab6.irf'
    )
    width = dotted_bank.instrument_profile.broad_lorentz_z
    original_width = width.value, width.free
    bank.load_instrument_file(str(source))

    sample_width = dotted_bank.microstructure['phase'].size_gauss
    sample_width.free = False
    project.analysis.aliases.create(id='file_width', param=width)
    project.analysis.aliases.create(id='sample_width', param=sample_width)
    project.analysis.constraints.create(
        id='width_rule', expression='sample_width = file_width + 0.006'
    )
    if recipient == 'bank':
        bank.load_instrument_file(str(removal))
        assert bank.instrument_file == removal.name, 'The unrelated bank can change source.'
    else:
        with pytest.raises(native.ERRORS, match=r'(?is)constraint.*width_rule') as refusal:
            dotted_bank.load_instrument_file(str(removal))
        assert 'bank.2.instrument_profile.broad_lorentz_z' in str(refusal.value), (
            'The refusal must identify the removed term by its full experiment name.'
        )
        proof.assert_replacement_instrument(bank, source)

    assert not dotted_bank.instrument_file, 'The constrained experiment keeps its provenance.'
    retained = dotted_bank.instrument_profile.broad_lorentz_z
    assert (retained.value, retained.free) == original_width, (
        'The constrained source keeps its original value and Free flag.'
    )
    proof.assert_cw_observations(bank)
    proof.assert_cw_observations(dotted_bank)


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
