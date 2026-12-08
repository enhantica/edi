# SPDX-License-Identifier: BSD-3-Clause
"""Instrument exchange and initial setup through the desktop experiment surface."""

import json
import os
import re
import subprocess
from pathlib import Path

import edi

from tests.fixtures import calibration_transitions as proof
from tests.fixtures import instrument_cif_source as native

ROOT = Path(__file__).resolve().parents[3]
EXPORT = """import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0

TestCase {
    name: "InstrumentExport"
    function test_exchange() {
        verify(Session.openProject(Probe.referenceUrl("before")), Session.lastError);
        const experiment = Session.project.currentExperiment;
        const exports = {};
        for (const suffix of ["cif", "irf"]) {
            const accepted = experiment.exportInstrument(DIRECTORY + "/exchange." + suffix);
            exports[suffix] = {accepted, diagnostic: experiment.lastError};
        }
        Session.closeProject();
        verify(Probe.appendNotes(Probe.referenceUrl("actual.json"), JSON.stringify({exports})),
               "Record the desktop exchange results");
    }
}
"""

SETUP = """import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0

Item {
    id: scene
    width: 1000
    height: 700
    TestCase {
        name: "InitialSetup"
        when: windowShown
        function test_controls() {
            const component = Qt.createComponent(SOURCE);
            compare(component.status, Component.Ready, component.errorString());
            for (const name of ["fresh", "measured"]) {
                verify(Session.openProject(Probe.referenceUrl(name)), Session.lastError);
                const project = Session.project;
                const group = component.createObject(scene, {
                    project, width: 900, pageShown: true
                });
                verify(group !== null, "Create the production experiment table");
                const fresh = name === "fresh";
                tryVerify(() => findChild(group, "experiments.loadInstrument.0") !== null,
                          3000, "The instrument menu control is present");
                const anchor = findChild(group, "experiments.loadInstrument.0");
                group.openInstrumentMenu(project.currentExperiment, anchor);
                const menu = findChild(group, "experiments.instrumentMenu");
                verify(menu !== null, "Inspect the production instrument menu");
                const actions = Array.from({length: menu.count}, (_, i) => menu.itemAt(i));
                const named = actions.filter(item => item && item.objectName.startsWith(
                    "experiments.instrument.")).map(item => item.objectName).sort();
                compare(named,
                        ["experiments.instrument.export", "experiments.instrument.fromFile"],
                        "Every published instrument menu action is initial load or exchange");
                const load = actions.find(
                    item => item && item.objectName === "experiments.instrument.fromFile");
                verify(load !== undefined, "Find the instrument-file action");
                compare(load.visible && load.enabled, fresh,
                        "Instrument loading is offered only for initial setup");
                const data = findChild(group, "experiments.loadData.0");
                compare(data !== null && data.visible && data.enabled, fresh,
                        "The initial observation button is offered only for an empty row");
                const replacement = findChild(group, "experiments.dataMore.0");
                compare(replacement !== null && replacement.visible && replacement.enabled, !fresh,
                        "A measured row offers ordinary observation replacement");
                menu.close();
                group.destroy();
                Session.closeProject();
            }
        }

        function test_experiment_import() {
            verify(Session.openProject(Probe.referenceUrl("fresh")), Session.lastError);
            const project = Session.project;
            verify(project.loadExperiments([Probe.referenceUrl("standard/experiments/bank.edi")]),
                   "Ordinary native experiment loading remains available: " + project.lastError);
            compare(project.experiments.count, 2, "The native experiment was added");
            tryCompare(project, "calculating", false, 5000, "The experiment read settles");
            verify(Session.saveAs(Probe.referenceUrl("imported")), Session.lastError);
            Session.closeProject();
        }
    }
}
"""


def run_app(folder, qml, name):
    script = folder / f'tst_{name}.qml'
    script.write_text(qml)
    binary = Path(os.environ.get('EDI_APP_TEST_RUNNER', ROOT / 'build/app/app/edi_app_tests'))
    assert binary.is_file(), 'Instrument setup and exchange use the actual desktop test host.'
    result = subprocess.run(
        [binary, '-input', script, '-o', '-,txt'],
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
        env={
            **os.environ,
            'EDI_ACCEPTANCE_REFERENCE': str(folder),
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
            'OMP_NUM_THREADS': '1',
        },
    )
    assert result.returncode == 0, (
        'The desktop checks must complete.\n' + result.stdout + result.stderr
    )


def test_app_export_names_or_preserves_the_thermal_offset(tmp_path):
    fields = native.CROSSOVER | dict.fromkeys([native.QUADRATIC, *native.TOF_RATES], 0)
    folder = tmp_path
    native.make_project(native.cif_text(fields | native.sample_terms(True), {}), tof=True).save_as(
        folder / 'before'
    )
    (folder / 'actual.json').touch()
    run_app(folder, EXPORT.replace('DIRECTORY', json.dumps(str(folder))), 'instrument_export')
    result = json.loads((folder / 'actual.json').read_text())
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
            native.cif_text(fields | native.sample_terms(True) | {proof.THERMAL: 0}, {}),
            tof=True,
            grid=native.default_grid(tof=True),
        )
        receiver.experiment.load_instrument_file(str(exchange))
        after = folder / f'after-{suffix}'
        receiver.save_as(after)
        proof.assert_values(proof.native_block(after, 'bank'), fields)


def test_app_distinguishes_first_instrument_load_from_observation_replacement(tmp_path):
    for name in ('fresh', 'measured'):
        text = native.cif_text(native.CW_LAW, {})
        project = native.make_project(text, tof=False, grid=native.default_grid(tof=False))
        project.experiment.name = 'sample'
        if name == 'measured':
            project.experiment.data = edi.PdCwlData(
                two_theta=[58.0, 59.0, 60.0],
                intensity_meas=[70.0, 72.0, 69.0],
                intensity_meas_su=[1.0, 1.0, 1.0],
            )
        project.save_as(tmp_path / name)
    proof.save_linked_standard(tmp_path / 'standard')
    source = (ROOT / 'app/qml/Pages/Experiment/ExperimentsGroup.qml').as_uri()
    run_app(tmp_path, SETUP.replace('SOURCE', json.dumps(source)), 'initial_setup')
    imported = edi.Project.load(tmp_path / 'imported')
    assert len(imported._constraints) == 0 and len(imported._aliases) == 0, (
        'The App must not transfer calibration links during ordinary native experiment loading.'
    )
