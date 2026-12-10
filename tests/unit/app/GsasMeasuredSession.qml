// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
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
}
