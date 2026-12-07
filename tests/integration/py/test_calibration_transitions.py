# SPDX-License-Identifier: BSD-3-Clause
"""Calibration survives replacement, measurement edits, and native transfer."""

import re

import edi
import pytest

from tests.fixtures import calibration_transitions as proof
from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_source_banks as banks


@pytest.mark.parametrize('case', proof.SOURCES, ids=lambda case: case.name)
@pytest.mark.parametrize('locked', [False, True], ids=['editing', 'held'])
@pytest.mark.parametrize('surface', ['python', 'cli'])
def test_change_instrument_resolves_old_calibration_relations(tmp_path, case, locked, surface):
    source, old = proof.stage_foreign(tmp_path, case, locked=locked)
    folder = tmp_path / 'before'
    project = edi.Project.load(folder)
    proof.assert_aliases(project, required=True)
    if surface == 'cli':
        args = ['--bank', case.bank] if case.bank else []
        result = proof.cli('instrument', 'load', folder, 'experiment1', source, *args)
        accepted, diagnostic = result.returncode == 0, result.stderr
        project = edi.Project.load(folder)
    else:
        try:
            project.experiment.load_instrument_file(str(source), case.bank or None)
            accepted, diagnostic = True, ''
        except native.ERRORS as error:
            accepted, diagnostic = False, str(error)

    if not accepted:
        assert re.search(proof.RELATION_ERROR, diagnostic), (
            f'A refused replacement must name the affected calibration relation: {diagnostic}'
        )
    proof.assert_aliases(project, name='experiment1', required=not accepted)
    saved = tmp_path / 'after'
    project.save_as(saved)
    reopened = proof.assert_native(
        saved,
        banks.expected_fields(case) if accepted else old,
        name='experiment1',
        locked=accepted or locked,
        relation=not accepted,
        rows=None if case.tof else proof.STANDARD,
    )
    if not case.tof:
        if not accepted:
            proof.assert_shared(reopened, 'experiment1')
        peer = proof.native_block(saved, 'peer')
        proof.assert_values(peer, old)


@pytest.mark.parametrize('kind', ['linked', 'embedded', 'grid'])
@pytest.mark.parametrize('locked', [False, True], ids=['editing', 'held'])
def test_python_native_calibration_handoff_and_measurement_swap(tmp_path, kind, locked):
    standard = proof.stage_native(tmp_path, locked=locked, data_kind=kind)
    project = proof.destination()
    bank = proof.transfer(project, standard.experiment)
    proof.assert_aliases(project, name='experiment1', required=True)
    assert bank.instrument_locked == locked, 'Native transfer carries the calibration hold.'
    before = tmp_path / 'transferred'
    project.save_as(before)
    proof.assert_native(before, standard.fields, name='experiment1', locked=locked)

    bank.data = proof.native_data(proof.OBS)
    proof.assert_measured(bank, proof.OBS)
    proof.assert_aliases(project, name='experiment1', required=True)
    folder = tmp_path / 'sample'
    project.save_as(folder)
    reopened = proof.assert_native(
        folder, standard.fields, name='experiment1', locked=locked, rows=proof.OBS
    )
    if kind != 'grid' and not locked:
        assert reopened.experiment.peak.broad_gauss_v.free, (
            'The independently enabled calibration term stays enabled in the editable experiment.'
        )
    result = proof.cli('instrument', 'lock', folder, 'experiment1')
    assert result.returncode == 0, (
        f'The native CLI must consume the sample project: {result.stderr}'
    )
    proof.assert_native(folder, standard.fields, name='experiment1', locked=True, rows=proof.OBS)


@pytest.mark.parametrize('locked', [False, True], ids=['editing', 'held'])
def test_saved_shared_group_keeps_calibration_on_data_swap(tmp_path, locked):
    standard = proof.stage_native(tmp_path, locked=locked, shared=True)
    project = edi.Project.load(standard.experiment.parents[1])
    proof.assert_shared(project, 'experiment1')
    project.experiments['peer'].peak.broad_gauss_u.value = 0.031
    project.experiment.data = proof.native_data(proof.OBS)
    project.calculate()
    folder = tmp_path / 'sample'
    project.save_as(folder)
    expected = standard.fields if locked else standard.fields | {proof.U: 0.031}
    reopened = proof.assert_native(
        folder, expected, name='experiment1', locked=locked, rows=proof.OBS
    )
    proof.assert_shared(reopened, 'experiment1')
    proof.assert_values(proof.native_block(folder, 'peer'), {proof.U: 0.031})


@pytest.mark.parametrize('surface', ['python', 'cli'])
def test_replacing_fullprof_correction_calibration_is_atomic(tmp_path, surface):
    pcr = proof.stage_pcr(tmp_path)
    project = edi.Project.load(pcr)
    project.experiment.data = proof.native_data(proof.STANDARD)
    name = project.experiment.name
    assert len(project._constraints) == 1, (
        'The independently authored PCR declares one V/W direction.'
    )
    proof.assert_aliases(project)
    folder = tmp_path / 'standard'
    project.save_as(folder)
    irf = tmp_path / 'lab6.irf'
    if surface == 'cli':
        result = proof.cli('instrument', 'load', folder, name, irf)
        accepted, diagnostic = result.returncode == 0, result.stderr
        project = edi.Project.load(folder)
    else:
        try:
            project.experiment.load_instrument_file(str(irf))
            accepted, diagnostic = True, ''
        except native.ERRORS as error:
            accepted, diagnostic = False, str(error)
    proof.assert_aliases(project)
    if not accepted:
        assert re.search(proof.RELATION_ERROR, diagnostic), (
            f'A refusal must name the PCR correction or relation: {diagnostic}'
        )
    saved = tmp_path / 'saved'
    project.save_as(saved)
    block = proof.native_block(saved, name)
    expected = {native.WAVELENGTH: 1.54056, native.WIDTH: 0.014, native.CW_ZERO: 0.02028}
    if not accepted:
        expected |= {
            '_peak_correction.broad_gauss_v': 0.003,
            '_peak_correction.broad_gauss_w': 0.007,
        }
    proof.assert_values(block, expected)
    proof.assert_aliases(edi.Project.load(saved))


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
        native.cif_text(fields | native.sample_terms(True) | {proof.THERMAL: 0}, {}), tof=True
    )
    receiver.experiment.load_instrument_file(str(export))
    saved = tmp_path / 'readback'
    receiver.save_as(saved)
    proof.assert_values(proof.native_block(saved, 'bank'), fields)


def test_fullprof_pcr_calibration_handoff_and_exchange(tmp_path):
    pcr = proof.stage_pcr(tmp_path)
    standard = edi.Project.load(pcr)
    assert len(standard._constraints) == 1, (
        'The PCR input declares one free calibration direction.'
    )
    original = tmp_path / 'standard'
    standard.save_as(original)
    target = proof.destination()
    target.structures.clear()
    for structure in standard.structures:
        target.structures.add_from_edi_path(original / 'structures' / f'{structure.name}.edi')
    name = standard.experiment.name
    target.experiments.add_from_edi_path(original / 'experiments' / f'{name}.edi')
    bank = target.experiments[name]
    proof.assert_aliases(target)
    assert len(target._constraints) == 1, 'The PCR relation must survive native experiment import.'
    bank.data = proof.native_data(proof.OBS)
    bank.instrument_locked = True
    folder = tmp_path / 'sample'
    target.save_as(folder)
    terms = {
        native.WAVELENGTH: 1.54056,
        native.CW_ZERO: 0.02028,
        proof.V: 0.0007,
        native.WIDTH: 0.014,
        '_peak_correction.broad_gauss_v': 0.003,
        '_peak_correction.broad_gauss_w': 0.007,
    }
    proof.assert_values(proof.native_block(folder, name), terms)
    reopened = edi.Project.load(folder)
    proof.assert_aliases(reopened)
    proof.assert_measured(reopened.experiments[name], proof.OBS)
    paired = tmp_path / 'fullprof'
    result = proof.cli('export-fullprof', folder, paired, '--fixed')
    assert result.returncode == 0, f'Paired FullProf must represent the sample: {result.stderr}'
    (exported,) = paired.glob('*.pcr')
    replay = edi.Project.load(exported)
    proof.assert_measured(replay.experiment, proof.OBS)
    replay.save_as(tmp_path / 'paired-readback')
    proof.assert_values(
        proof.native_block(tmp_path / 'paired-readback', replay.experiment.name), terms
    )
    for suffix in ('cif', 'irf'):
        exchange = tmp_path / f'instrument.{suffix}'
        result = proof.cli('instrument', 'save', folder, name, exchange)
        assert result.returncode == 0, f'{suffix} must represent the width law: {result.stderr}'
        replay.experiment.load_instrument_file(str(exchange))
        after = tmp_path / f'{suffix}-readback'
        replay.save_as(after)
        proof.assert_values(
            proof.native_block(after, replay.experiment.name),
            {
                native.WAVELENGTH: 1.54056,
                proof.V: 0.0037,
                native.WIDTH: 0.021,
            },
        )
