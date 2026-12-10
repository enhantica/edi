// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0

ExperimentWorkflowSession {
    property var gsasInput

    function prepare(supplied = true) {
        resetProject(false);
        const record = SettingsProof.fileObservation(mailbox, "gsas.json");
        verify(record.exists, "The GSAS load uses independently authored detector files");
        gsasInput = JSON.parse(record.text);
        const project = Session.project;
        verify(project.createExperiment(), "The measured data has a powder experiment to load into");
        verify(project.setExperimentType(project.currentExperimentIndex, "beamMode", "time-of-flight"),
               "The initial experiment uses a TOF instrument");
        if (supplied) {
            project.currentExperiment.instrument.parameterNamed("setup_twotheta_bank").value = 84.5;
            project.currentExperiment.instrument.parameterNamed("calib_d_to_tof_linear").value = 5112.75;
        }
        return project;
    }

    function observations(project, expected) {
        tryVerify(() => !project.readingData && measured(project.currentExperiment).length === expected.length,
                  5000, "The selected dataset exposes all its authored bins");
        compare(measured(project.currentExperiment), expected,
                "The actual app agrees with the independently specified Python witness in x, Y and sigma");
    }

    function calibration(project, angle, difc) {
        const instrument = project.currentExperiment.instrument;
        compare(instrument.parameterNamed("setup_twotheta_bank").value, angle,
                "The loaded detector angle follows the supplied-calibration policy");
        compare(instrument.parameterNamed("calib_d_to_tof_linear").value, difc,
                "The loaded DIFC follows the supplied-calibration policy");
    }

    function savedState(project) {
        return [project.experimentGroups.count, project.datasets.count, project.scan,
                project.modified, project.canUndo, project.currentExperiment.name,
                measured(project.currentExperiment)];
    }

    function refuse(project, start, filename) {
        project.askDataLoadOptions = false;
        const before = savedState(project);
        const settlements = [];
        const record = (id, loaded) => settlements.push([id, loaded]);
        project.dataLoadSettled.connect(record);
        try {
            if (start()) {
                tryVerify(() => settlements.length > 0 || project.dataLoadQuestion.active,
                          5000, "The data request reports a load decision");
                verify(!project.dataLoadQuestion.active,
                       "The invalid batch is refused before the app offers to publish it");
                compare(settlements[0], [project.startedDataLoad(), false],
                        "The failed request reports that no measurements were published");
            }
            verify(project.lastError.includes(filename),
                   "The user can identify the rejected GSAS file: " + project.lastError);
            compare(savedState(project), before,
                    "A refused GSAS request preserves data, experiment structure and Undo");
        } finally {
            project.dataLoadSettled.disconnect(record);
        }
    }

    function check_uncalibrated() {
        const project = prepare(false);
        loadWithoutAdjusting(project, () => project.loadDataInto(project.currentExperiment, gsasInput.single));
        observations(project, gsasInput.rows);
        compare(project.experimentGroups.count, 1, "A single GSAS bank stays in one experiment");
        calibration(project, 76.25, 4321.125);
    }

    function check_calibrated() {
        const project = prepare();
        loadWithoutAdjusting(project, () => project.loadDataInto(project.currentExperiment, gsasInput.single));
        observations(project, gsasInput.rows);
        calibration(project, 84.5, 5112.75);
    }

    function check_two_banks() {
        const project = prepare(false);
        loadWithoutAdjusting(project, () => project.loadDataInto(project.currentExperiment, gsasInput.banked));
        compare(project.experimentGroups.count, 1, "Two GSAS banks share one experiment");
        compare(project.bankLabels.length, 2, "Only the two detector banks can be selected");
        project.currentBank = 0;
        observations(project, gsasInput.rows);
        calibration(project, 76.25, 4321.125);
        project.currentBank = 1;
        observations(project, gsasInput.otherRows);
        calibration(project, 93.5, 5019.25);
    }

    function check_link_refused() {
        const project = prepare();
        verify(Session.saveAs(gsasInput.project), "The initial project has a native data directory");
        refuse(project, () => project.loadDatasets(project.currentExperiment, [gsasInput.single], true, false),
               "centre.gss");
        verify(/copy data into the project/i.test(project.lastError),
               "The refusal names the action that loads the GSAS observations into the project");
    }

    function check_bad_middle() {
        const project = prepare();
        verify(Session.saveAs(gsasInput.project), "The initial project has a native data directory");
        refuse(project, () => project.loadDatasets(project.currentExperiment, gsasInput.bad, true, true),
               "broken.gss");
    }

    function check_copy_scan() {
        const project = prepare();
        verify(Session.saveAs(gsasInput.project), "The initial project has a native data directory");
        loadWithoutAdjusting(project, () => project.loadDatasets(project.currentExperiment, gsasInput.good, true, true));
        tryCompare(project, "scan", true, 5000, "The complete batch creates a sequential scan");
        compare(project.datasets.count, gsasInput.good.length, "Each selected GSAS file becomes one dataset");
        verify(Session.save(), "Ordinary Save records the scan with its copied observations: " + Session.lastError);
    }
    function check_dialog_default_copies() {
        const project = prepare();
        verify(Session.saveAs(gsasInput.project), "The large selection has a native project to hold its copies");
        openPage({page: AppState.Page.Experiment, group: "experiments"});
        pageControl("group.experiments").askDatasets(project.currentExperiment, gsasInput.good);
        let choice;
        tryVerify(() => {
            settle();
            choice = Probe.objectsNamed(app, "datasets.choice").find(item => item.opened);
            return choice !== undefined;
        }, 8000, "The ordinary multi-file selector brings up the large-selection choices");
        compare(choice.asScan, true, "The large selection retains the normal scan default");
        const copy = findChild(choice.contentItem, "datasets.copy");
        verify(copy?.visible && copy.checked && !copy.enabled,
               "The dialog informs the user that these GSAS files will be copied before confirmation");
        loadWithoutAdjusting(project, () => click(choice.standardButton(Dialog.Ok)));
        compare(project.datasets.count, gsasInput.good.length, "Confirming the default publishes all selected GSAS datasets");
        verify(Session.save(), "Ordinary Save records the scan started with the default choices");
    }

    function check_banked_replacement() {
        const project = prepare(false);
        loadWithoutAdjusting(project, () => project.loadDataInto(project.currentExperiment, gsasInput.banked));
        const calibrations = [[83.125, 4801.5, 23.75], [91.375, 5744.25, 38.125]];
        for (let bank = 0; bank < 2; ++bank) {
            project.currentBank = bank;
            const experiment = project.currentExperiment;
            experiment.instrument.parameterNamed("setup_twotheta_bank").value = calibrations[bank][0];
            experiment.instrument.parameterNamed("calib_d_to_tof_linear").value = calibrations[bank][1];
            experiment.peakGaussian.parameterNamed("broad_gauss_sigma_0").value = calibrations[bank][2];
        }
        loadWithoutAdjusting(project, () => project.loadDataInto(project.currentExperiment, gsasInput.replacement));
        const witness = {
            1010: {rows: [[1010, 9, 0.5], [1030, 12, 0.75], [1050, 8, 0.25]], parameters: calibrations[0]},
            1210: {rows: [[1210, 11, 1], [1230, 16, 1], [1250, 21, 1]], parameters: calibrations[1]}
        };
        compare(project.experimentGroups.count, 1, "Replacing a banked file keeps its existing experiment group");
        compare(project.bankLabels.length, 2, "The replacement provides both detector banks");
        const observed = [];
        for (let bank = 0; bank < 2; ++bank) {
            project.currentBank = bank;
            tryVerify(() => !project.calculating && Probe.datasetReady(project) &&
                            witness[measured(project.currentExperiment)[0]?.[0]] !== undefined,
                      5000, "The selected replacement detector has its own measured data");
            const x = measured(project.currentExperiment)[0][0];
            observed.push(x);
            const record = witness[x];
            observations(project, record.rows);
            calibration(project, record.parameters[0], record.parameters[1]);
            compare(project.currentExperiment.peakGaussian.parameterNamed("broad_gauss_sigma_0").value,
                    record.parameters[2], "Reordering source banks cannot swap their existing peak profiles");
        }
        compare(observed.sort(), [1010, 1210], "Each replacement detector is inspected once");
    }

    function check_temperature_scan() {
        const project = prepare();
        verify(Session.saveAs(gsasInput.project), "The temperature scan has a directory for native copies");
        loadWithoutAdjusting(project, () => project.loadDatasets(project.currentExperiment, gsasInput.thermal, true, true));
        const rules = project.analysis.sequentialExtract;
        compare(rules.count, 0, "The scan starts without a manually authored extraction rule");
        rules.append();
        compare(Probe.rows(rules)[0].target, "diffrn.ambient_temperature",
                "Appending the standard rule suggests the sample temperature");
        openPage({page: AppState.Page.Experiment, group: "datasets"});
        const expected = [["point-0.xye", "281.375"], ["point-1.xye", "304.625"], ["point-2.xye", ""]];
        for (let row = 0; row < expected.length; ++row) {
            project.currentExperimentIndex = row;
            tryVerify(() => {
                settle();
                const dataset = Probe.rows(project.datasets)[row];
                return dataset?.file === expected[row][0] && dataset.extracted?.length === 1 &&
                       String(dataset.extracted[0]).trim().split(/\s/)[0] === expected[row][1];
            }, 8000, "The actual suggested extraction reads the copied detector temperature or leaves it blank");
        }
    }

}
