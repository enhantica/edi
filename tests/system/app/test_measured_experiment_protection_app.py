# SPDX-License-Identifier: BSD-3-Clause
"""Published desktop actions preserve ordinary observations and calibration."""

import json
import re
import shutil

import edi
import gemmi
import pytest

from tests.fixtures import calibration_transitions as proof
from tests.integration.py.test_measured_experiment_protection import (
    REFUSAL,
    columns,
    initial,
    instrument_file,
    measured,
)
from tests.system.app.test_calibration_transitions_app import ROOT, run_app

APP = """import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad
import "SaveOutcome.js" as SaveOutcome

TestCase {
    name: "MeasuredExperimentProtection"

    property var app
    Component { id: window; Main { width: 1300; height: 900; visible: true } }
    SignalSpy { id: refusal; target: Session.project; signalName: "refused" }

    function cleanup() {
        Session.closeProject();
        if (app) {
            app.close();
            app.destroy();
        }
    }

    function test_action() {
        const route = ROUTE;
        verify(Session.openProject(Probe.referenceUrl("before")), Session.lastError);
        const project = Session.project;
        app = window.createObject(null);
        verify(app !== null, "The production window receives one-way confirmations");
        tryVerify(() => project.readyForEdit(), 8000, "Opening the original project settles");
        const experiment = project.currentExperiment;
        project.askDataLoadOptions = false;
        const replacesText = ["text-axis", "text-counts", "text-sigma",
                              "text-drop-observations"].includes(route);
        const replacesData = ["loadData", "loadDataInto", "loadDatasets", "loadScan",
                              "loadDatasetFolder", "loadSeriesOfJointFits"].includes(route);
        const state = () => [project.experiments.count, project.datasets.count, project.scan,
                             project.canUndo, project.modified, experiment.text.inputText];
        const before = state();
        refusal.clear();
        const data = Probe.referenceUrl("datasets/1_a.xy");
        const files = ["1_a", "1_b", "2_a", "2_b"].map(
            name => Probe.referenceUrl("datasets/" + name + ".xy"));
        let accepted = false;
        let diagnostic = "";
        switch (route) {
        case "loadData":
            accepted = project.loadData(0, data);
            break;
        case "loadDataInto":
            accepted = project.loadDataInto(experiment, data);
            break;
        case "loadDatasets":
            accepted = project.loadDatasets(experiment, [data], false, true);
            break;
        case "loadScan":
            accepted = project.loadDatasets(experiment, [data, files[2]], true, true);
            break;
        case "loadDatasetFolder": {
            // The folder formerly implied Scan. Listing now precedes an explicit scan attempt.
            let listed;
            const record = (target, paths) => {
                if (target === experiment)
                    listed = Array.from(paths);
            };
            project.datasetFolderListed.connect(record);
            try {
                project.listDatasetFolder(experiment, Probe.referenceUrl("datasets"));
                tryVerify(() => listed !== undefined, 8000,
                          "The measured experiment's folder is listed");
            } finally {
                project.datasetFolderListed.disconnect(record);
            }
            accepted = project.loadDatasets(experiment, listed, true, true);
            break;
        }
        case "loadSeriesOfJointFits":
            accepted = project.loadSeriesOfJointFits(experiment, files, false);
            break;
        case "loadExperiments":
            accepted = project.loadExperiments([Probe.referenceUrl("duplicate.edi")]);
            break;
        case "loadExperimentWithStructures":
            accepted = project.loadExperimentWithStructures(Probe.referenceUrl("duplicate.edi"),
                [Probe.referenceUrl("before/structures/phase.edi")], "existing bank");
            break;
        case "locateDataFile":
            accepted = project.locateDataFile(experiment, data);
            break;
        case "setRange":
            experiment.setRange(63, 65, 1);
            diagnostic = experiment.lastError;
            break;
        case "measured-type":
            accepted = project.setExperimentType(0, "radiationProbe", "neutron");
            break;
        case "peak-profile":
            experiment.peakType = "cwl_gaussian";
            diagnostic = experiment.lastError;
            accepted = diagnostic === "";
            break;
        case "loadInstrumentFile":
            accepted = experiment.loadInstrumentFile(INSTRUMENT, "");
            diagnostic = experiment.lastError;
            break;
        case "radiationProbe":
        case "beamMode":
        case "sampleForm":
            accepted = project.setExperimentType(0, route, {
                radiationProbe: "neutron", beamMode: "constant wavelength",
                sampleForm: "single crystal",
            }[route]);
            break;
        default:
            verify(route.startsWith("text-"),
                   "Every test row must reach a public desktop action");
            diagnostic = project.applyText(
                experiment.text.file, Probe.readReferenceFile("candidate.edi"));
            accepted = diagnostic === "";
        }
        if (route === "text-clear-calibration")
            verify(findChild(app, "text.replaceData") === null,
                   "A required calibration cannot be deleted by confirmation");
        if (replacesText || replacesData) {
            verify(!accepted, "The action is held until the user confirms the loss");
            const questionName = replacesText ? "text.replaceData" : "datasets.replaceData";
            const question = findChild(app, questionName);
            verify(question, "The attempted replacement asks its own one-way question");
            tryVerify(() => question.opened, 5000,
                      "The confirmation appears before a choice is made");
            const consequence = question.consequence;
            verify(/(?:replaces the data|changes or removes measured data)/i.test(consequence),
                   "The confirmation explains the loss of measured data");
            compare(state(), before,
                    "Without confirmation, the measured experiment and Undo are unchanged");
            let settled;
            if (replacesText) {
                verify(/confirm the change of the measured data/i.test(diagnostic),
                       "Text tells the user that these changes require confirmation");
                project.whenTextSettled(reason => { settled = reason; });
            }
            MeasuredLoad.answerOneWay(this, question, false);
            if (replacesText) {
                tryVerify(() => settled !== undefined, 5000, "Cancel settles the held text edit");
                verify(/measured data were kept/i.test(settled),
                       "Cancel tells the user the text was not applied");
            }
            compare(state(), before, "Cancel preserves the observations and Undo");
            diagnostic = replacesText ? settled : consequence;
        }
        tryVerify(() => !project.listingDatasetFolder && !project.loadingData
                        && !project.calculating,
                  8000, "The public action must finish before state is checked");
        const refusalMessage = refusal.count ? refusal.signalArguments[0][0] : "";
        diagnostic = diagnostic || project.lastError || refusalMessage;
        verify(Probe.appendNotes(Probe.referenceUrl("result.json"),
                                 JSON.stringify({
                                     accepted, diagnostic, count: project.experiments.count
                                 })),
               "Record the desktop action and its reason");
        SaveOutcome.verifySave(this, Session, () => Session.saveAs(Probe.referenceUrl("after")),
                               "Saved state must remain valid");
    }
}
"""


def run_protection_app(folder, route, instrument, name):
    for helper in ('MeasuredLoad.js', 'SaveOutcome.js'):
        shutil.copyfile(ROOT / 'tests/unit/app' / helper, folder / helper)
    run_app(
        folder,
        APP.replace('ROUTE', json.dumps(route)).replace('INSTRUMENT', json.dumps(str(instrument))),
        name,
    )


def calibration(bank):
    wavelength = getattr(bank.instrument, 'setup_wavelength', None)
    width = getattr(bank.instrument_profile, 'broad_gauss_w', None)
    monochromator = getattr(bank.instrument, 'setup_monochromator_twotheta', None)
    difc = getattr(bank.instrument, 'calib_d_to_tof_linear', None)
    sigma = getattr(bank.instrument_profile, 'broad_gauss_sigma_2', None)
    return (
        bank.instrument_file,
        tuple(
            None if parameter is None else (parameter.value, parameter.free)
            for parameter in (wavelength, width, monochromator, difc, sigma)
        ),
    )


def text_candidate(folder, route):
    path = folder / 'before/experiments/bank.edi'
    document = gemmi.cif.read_file(str(path))
    block = document.sole_block()
    if route == 'text-clear-calibration':
        block.find(['_instrument.setup_monochromator_twotheta']).erase()
    elif route == 'text-drop-observations':
        for item in block:
            if item.loop is not None and '_data.intensity_meas' in item.loop.tags:
                item.erase()
                break
        block.find(['_background.type']).erase()
        for field, value in (('min', '58'), ('max', '63'), ('step', '1')):
            block.set_pair(f'_data_range.two_theta_{field}', value)
    elif route.startswith('text-'):
        tag = {
            'text-axis': '_data.two_theta',
            'text-counts': '_data.intensity_meas',
            'text-sigma': '_data.intensity_meas_su',
        }[route]
        column = block.find_values(tag)
        column[0] = f'{float(column[0]) + 0.5:.17g}'
    else:
        return
    document.write_file(str(folder / 'candidate.edi'))


@pytest.mark.parametrize(
    'route',
    [
        'loadData',
        'loadDataInto',
        'loadDatasets',
        'loadScan',
        'loadDatasetFolder',
        'loadSeriesOfJointFits',
        'loadExperiments',
        'loadExperimentWithStructures',
        'locateDataFile',
        'setRange',
        'measured-type',
        'loadInstrumentFile',
        'text-axis',
        'text-counts',
        'text-sigma',
        'text-drop-observations',
    ],
)
def test_app_public_actions_preserve_measured_experiment(tmp_path, route):
    project = measured()
    project.save_as(tmp_path / 'before')
    (tmp_path / 'duplicate.edi').write_text((tmp_path / 'before/experiments/bank.edi').read_text())
    text_candidate(tmp_path, route)
    (tmp_path / 'datasets').mkdir()
    for name in ('1_a', '1_b', '2_a', '2_b'):
        (tmp_path / f'datasets/{name}.xy').write_text('65 29 1\n66 25 2\n67 27 3\n')
    source = proof.write_cw_irf(tmp_path / 'replacement.irf', replacement=True)
    (tmp_path / 'result.json').touch()
    run_protection_app(tmp_path, route, source, 'protected_observations')
    result = json.loads((tmp_path / 'result.json').read_text())
    assert result['count'] == 1, f'{route} must keep the original experiment and row count'
    reopened = edi.Project.load(tmp_path / 'after').experiment
    if route == 'loadInstrumentFile':
        assert result['accepted'], 'Measured experiments may replace calibration.'
        proof.assert_replacement_instrument(reopened, source)
        assert not reopened.instrument_profile.broad_gauss_w.free, (
            'The replaced Gaussian width must remain fixed after reopening.'
        )
        assert columns(reopened) == columns(project.experiment), (
            'Instrument replacement must preserve all observations after Save and reopen.'
        )
        return
    if route.startswith('text-'):
        assert not result['accepted'] and 'measured data were kept' in result['diagnostic'], (
            'Cancel says that the text edit preserving the measured data was refused'
        )
    elif route in {
        'loadData',
        'loadDataInto',
        'loadDatasets',
        'loadScan',
        'loadDatasetFolder',
        'loadSeriesOfJointFits',
    }:
        assert not result['accepted'] and 'replaces the data' in result['diagnostic'], (
            'Loading does not replace the measurements without the affirmative answer'
        )
    else:
        assert re.search(REFUSAL + r'|no missing data file', result['diagnostic']), (
            f'{route} must name why an ordinary measured experiment cannot be changed: {result}'
        )
    assert (columns(reopened), calibration(reopened)) == (
        columns(project.experiment),
        calibration(project.experiment),
    ), f'{route} must preserve all observations and calibration after Save and reopen'


@pytest.mark.parametrize('state', ['loaded-instrument', 'legacy-lock'])
@pytest.mark.parametrize(
    'route', ['radiationProbe', 'beamMode', 'sampleForm', 'peak-profile', 'text-clear-calibration']
)
def test_app_public_type_and_text_actions_preserve_calibration(tmp_path, state, route):
    tof = route == 'beamMode'
    project = initial(tof=tof)
    source = instrument_file(tmp_path, tof=tof)
    bank = project.experiment
    bank.load_instrument_file(str(source))
    if route == 'text-clear-calibration':
        bank.instrument.setup_monochromator_twotheta.value = 37.5
    project.save_as(tmp_path / 'before')
    text_candidate(tmp_path, route)
    if state == 'legacy-lock':
        path = tmp_path / 'before/experiments/bank.edi'
        path.write_text(path.read_text() + '\n_instrument_file.locked yes\n')
    (tmp_path / 'result.json').touch()
    run_protection_app(tmp_path, route, source, 'protected_calibration')
    result = json.loads((tmp_path / 'result.json').read_text())
    if route == 'text-clear-calibration':
        assert not result['accepted'], 'Deleting required instrument calibration is refused'
        assert (
            '_instrument.setup_monochromator_twotheta' in result['diagnostic']
            and 'instrument file record' in result['diagnostic']
            and 'cannot be deleted' in result['diagnostic']
        ), f'{route} must explain why deletion cannot be confirmed: {result}'
    elif not result['accepted']:
        assert re.search(REFUSAL, result['diagnostic']), (
            f'{route} must name why the held calibration cannot be cleared: {result}'
        )
    assert result['count'] == 1, f'{route} must retain the existing experiment'
    reopened = edi.Project.load(tmp_path / 'after').experiment
    assert calibration(reopened) == calibration(bank), (
        f'{route} can only succeed if the authored instrument and its Free flags survive'
    )
