# SPDX-License-Identifier: BSD-3-Clause
"""Calibration transitions through the same desktop models as the experiment table."""

import json
import os
import re
import subprocess
from pathlib import Path

import edi
import pytest

from tests.fixtures import calibration_transitions as proof
from tests.fixtures import instrument_cif_source as native
from tests.fixtures import instrument_source_banks as banks

ROOT = Path(__file__).resolve().parents[3]
QML = """import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0

TestCase {
    name: "CalibrationTransitions"
    function test_transition_data() {
        return JSON.parse(Probe.readReferenceFile("cases.json"));
    }

    function test_transition(row) {
        const url = file => Probe.referenceUrl(row.tag + "/" + file);
        const folder = row.operation === "transfer" ? "destination"
                     : row.operation === "swap" ? "standard" : "before";
        verify(Session.openProject(url(folder)), "Open the saved receiver: " + Session.lastError);
        const project = Session.project;
        project.askDataLoadOptions = false;
        let loaded = true;
        let changed = true;
        let diagnostic = "";
        let beforeSwap = true;
        if (row.operation === "transfer") {
            loaded = project.loadExperiments([url("standard/experiments/experiment1.edi")]);
            diagnostic = project.lastError;
            if (loaded) {
                tryCompare(project, "calculating", false, 5000, "The native transfer settles");
                Session.setNextSaveData("linked");
                beforeSwap = Session.saveAs(url("transferred"));
                changed = project.loadDataInto(project.currentExperiment, url("sample.xye"));
                tryCompare(project, "loadingData", false, 5000, "The new measured data settles");
                diagnostic = project.lastError;
            }
        } else if (row.operation === "swap") {
            changed = project.loadDataInto(project.currentExperiment, url("sample.xye"));
            tryCompare(project, "loadingData", false, 5000, "The new measured data settles");
            diagnostic = project.lastError;
        } else if (row.operation === "replace") {
            const experiment = project.currentExperiment;
            changed = experiment.loadInstrumentFile(row.path, row.bank);
            diagnostic = experiment.lastError;
        }
        tryCompare(project, "calculating", false, 5000, "The edit calculation settles");
        const experiment = project.currentExperiment;
        const name = experiment ? experiment.name : "";
        const measured = experiment ? Array.from(experiment.measCalcPoints().meas) : [];
        const held = experiment ? experiment.instrumentLock === "locked" : false;
        Session.setNextSaveData("linked");
        const saved = Session.saveAs(url("after"));
        const saveError = Session.lastError;
        let exports = {};
        if (saved && experiment && row.operation !== "replace") {
            for (const suffix of ["cif", "irf"]) {
                const file = row.directory + "/exchange." + suffix;
                const accepted = experiment.exportInstrument(file);
                exports[suffix] = {accepted, diagnostic: experiment.lastError};
            }
            if (row.operation !== "export") {
                const paired = Session.exportFullProf(url("."), true);
                exports.pcr = {accepted: paired, diagnostic: Session.lastError};
            }
        }
        Session.closeProject();
        verify(Probe.appendNotes(url("actual.json"), JSON.stringify({
            loaded, changed, diagnostic, beforeSwap, name, measured, held, saved, saveError,
            exports
        })), "Record the desktop operation and its scientific state");
    }
}
"""


FOREIGN = tuple(
    (f'{case.name}-{state}', case, state == 'held')
    for case in proof.SOURCES
    for state in ('editing', 'held')
)
TRANSFERS = tuple(
    (f'native-{kind}-{state}', kind, state == 'held')
    for kind in ('linked', 'embedded', 'grid')
    for state in ('editing', 'held')
)


@pytest.fixture(scope='module')
def desktop_transitions(tmp_path_factory):
    root = tmp_path_factory.mktemp('calibration-transitions')
    rows = []
    for tag, case, locked in FOREIGN:
        folder = root / tag
        folder.mkdir()
        source, _ = proof.stage_foreign(folder, case, locked=locked)
        rows.append({'tag': tag, 'operation': 'replace', 'path': str(source), 'bank': case.bank})
    for tag, kind, locked in TRANSFERS:
        folder = root / tag
        folder.mkdir()
        proof.stage_native(folder, locked=locked, data_kind=kind)
        proof.destination().save_as(folder / 'destination')
        rows.append({'tag': tag, 'operation': 'transfer', 'directory': str(folder)})
    for locked in (False, True):
        tag = 'shared-held' if locked else 'shared-editing'
        folder = root / tag
        folder.mkdir()
        proof.stage_native(folder, locked=locked, shared=True)
        rows.append({'tag': tag, 'operation': 'swap', 'directory': str(folder)})
    folder = root / 'unlinked-control'
    folder.mkdir()
    control = native.make_project(
        native.cif_text(proof.calibration_fields() | proof.FULLPROF_XRAY, {}), tof=False
    )
    control.experiment.name = 'experiment1'
    control.save_as(folder / 'standard')
    (folder / 'sample.xye').write_text(
        ''.join(' '.join(map(str, row)) + '\n' for row in proof.OBS)
    )
    rows.append({'tag': 'unlinked-control', 'operation': 'swap', 'directory': str(folder)})
    folder = root / 'pcr-correction'
    folder.mkdir()
    pcr = proof.stage_pcr(folder)
    standard = edi.Project.load(pcr)
    standard.save_as(folder / 'before')
    rows.append({
        'tag': 'pcr-correction',
        'operation': 'replace',
        'path': str(folder / 'lab6.irf'),
        'bank': '',
    })
    folder = root / 'thermal-offset'
    folder.mkdir()
    fields = native.CROSSOVER | dict.fromkeys([native.QUADRATIC, *native.TOF_RATES], 0)
    native.make_project(native.cif_text(fields | native.sample_terms(True), {}), tof=True).save_as(
        folder / 'before'
    )
    rows.append({'tag': 'thermal-offset', 'operation': 'export', 'directory': str(folder)})
    for row in rows:
        (root / row['tag'] / 'actual.json').touch()
    (root / 'cases.json').write_text(json.dumps(rows))
    script = root / 'tst_calibration_transitions.qml'
    script.write_text(QML)
    binary = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert binary.is_file(), 'Calibration edits must use the real desktop test host.'
    result = subprocess.run(
        [binary, '-input', script, '-o', '-,txt'],
        capture_output=True,
        text=True,
        timeout=70,
        check=False,
        env={
            **os.environ,
            'EDI_ACCEPTANCE_REFERENCE': str(root),
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
            'OMP_NUM_THREADS': '1',
        },
    )
    assert result.returncode == 0, (
        'The desktop must record every transition.\n' + result.stdout + result.stderr
    )
    return root


def read_case(root, tag):
    folder = root / tag
    return folder, json.loads((folder / 'actual.json').read_text())


@pytest.mark.parametrize(('tag', 'case', 'locked'), FOREIGN, ids=[row[0] for row in FOREIGN])
def test_app_instrument_replacement_resolves_relations(desktop_transitions, tag, case, locked):
    folder, result = read_case(desktop_transitions, tag)
    accepted = result['changed']
    if not accepted:
        assert re.search(proof.RELATION_ERROR, result['diagnostic']), (
            f'A refused replacement must name the affected calibration relation: {result}'
        )
    assert result['saved'], f'The receiving experiment must remain saveable: {result}'
    reopened = proof.assert_native(
        folder / 'after',
        banks.expected_fields(case) if accepted else banks.receiver_fields(case),
        name='experiment1',
        locked=accepted or locked,
        relation=not accepted,
        rows=None if case.tof else proof.STANDARD,
    )
    if not case.tof:
        if not accepted:
            proof.assert_shared(reopened, 'experiment1')
        proof.assert_values(
            proof.native_block(folder / 'after', 'peer'), banks.receiver_fields(case)
        )


@pytest.mark.parametrize(('tag', 'kind', 'locked'), TRANSFERS, ids=[row[0] for row in TRANSFERS])
def test_app_native_transfer_and_generated_name_data_swap(desktop_transitions, tag, kind, locked):
    folder, result = read_case(desktop_transitions, tag)
    assert result['loaded'] and result['beforeSwap'], (
        f'The native calibration must transfer from {kind} input: {result}'
    )
    proof.assert_native(
        folder / 'transferred', proof.calibration_fields(), name='experiment1', locked=locked
    )
    assert result['changed'] and result['saved'], (
        f'The new XYE measurements must persist: {result}'
    )
    assert result['name'] == 'sample', 'The generated name must follow the new measurement file.'
    assert result['measured'] == list(proof.OBS[:, 1]), (
        'The live App must expose the new observations.'
    )
    assert result['held'] == locked, (
        'The App must preserve the calibration hold across the data swap.'
    )
    assert result['saved'], f'The sample experiment must remain saveable: {result}'
    proof.assert_native(
        folder / 'after',
        proof.calibration_fields(),
        name='sample',
        locked=locked,
        rows=proof.OBS,
        link='sample.xye',
    )
    exchange = folder / 'exchange.cif'
    status = result['exports']['cif']
    assert status['accepted'], f'CIF must export the calibrated sample instrument: {status}'
    receiver = native.make_project(
        native.cif_text(proof.calibration_fields() | {native.CW_ZERO: 0}, {}), tof=False
    )
    receiver.experiment.load_instrument_file(str(exchange))
    receiver.save_as(folder / 'cif-replay')
    proof.assert_values(
        proof.native_block(folder / 'cif-replay', 'bank'), proof.calibration_fields()
    )
    status = result['exports']['pcr']
    assert status['accepted'], f'Paired FullProf must export the calibrated sample: {status}'
    (pcr,) = folder.glob('*/*.pcr')
    replay = edi.Project.load(pcr)
    proof.assert_measured(replay.experiment, proof.OBS)
    replay.save_as(folder / 'pcr-replay')
    proof.assert_values(
        proof.native_block(folder / 'pcr-replay', replay.experiment.name),
        proof.calibration_fields(),
    )


@pytest.mark.parametrize('locked', [False, True], ids=['editing', 'held'])
def test_app_data_replacement_keeps_shared_group(desktop_transitions, locked):
    tag = 'shared-held' if locked else 'shared-editing'
    folder, result = read_case(desktop_transitions, tag)
    assert result['changed'] and result['saved'], f'The shared sample edit must persist: {result}'
    reopened = proof.assert_native(
        folder / 'after',
        proof.calibration_fields(),
        name='sample',
        locked=locked,
        rows=proof.OBS,
        link='sample.xye',
    )
    proof.assert_shared(reopened, 'sample')


def test_app_unlinked_generated_name_data_swap_control(desktop_transitions):
    folder, result = read_case(desktop_transitions, 'unlinked-control')
    assert result['changed'] and result['saved'], f'The unlinked data swap must persist: {result}'
    proof.assert_native(
        folder / 'after',
        proof.calibration_fields(),
        name='sample',
        locked=False,
        rows=proof.OBS,
        link='sample.xye',
        relation=False,
    )


def test_app_instrument_replacement_preserves_or_refuses_pcr_relations(desktop_transitions):
    folder, result = read_case(desktop_transitions, 'pcr-correction')
    if not result['changed']:
        assert re.search(proof.RELATION_ERROR, result['diagnostic']), (
            f'A refusal must name the PCR relation it cannot retain: {result}'
        )
    assert result['saved'], f'The PCR-calibrated project must remain saveable: {result}'
    project = edi.Project.load(folder / 'after')
    proof.assert_aliases(project)
    block = proof.native_block(folder / 'after', project.experiment.name)
    fields = {native.WAVELENGTH: 1.54056, native.WIDTH: 0.014, native.CW_ZERO: 0.02028}
    if not result['changed']:
        fields |= {
            '_peak_correction.broad_gauss_v': 0.003,
            '_peak_correction.broad_gauss_w': 0.007,
        }
    proof.assert_values(block, fields)


def test_app_export_names_or_preserves_the_thermal_offset(desktop_transitions):
    folder, result = read_case(desktop_transitions, 'thermal-offset')
    fields = native.CROSSOVER | dict.fromkeys([native.QUADRATIC, *native.TOF_RATES], 0)
    for suffix in ('cif', 'irf'):
        status = result['exports'][suffix]
        exchange = folder / f'exchange.{suffix}'
        if not status['accepted'] and suffix == 'irf':
            assert re.search(r'(?i)thermal.offset|Zerot', status['diagnostic']), (
                f'A refused FullProf export must name its thermal offset: {status}'
            )
            assert not exchange.exists(), 'Refusal must not leave a misleading exchange file.'
            continue
        assert status['accepted'], f'The desktop must export the calibrated crossover: {status}'
        receiver = native.make_project(
            native.cif_text(fields | native.sample_terms(True) | {proof.THERMAL: 0}, {}), tof=True
        )
        receiver.experiment.load_instrument_file(str(exchange))
        after = folder / f'after-{suffix}'
        receiver.save_as(after)
        proof.assert_values(proof.native_block(after, 'bank'), fields)
