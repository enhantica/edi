// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad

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
        tryVerify(() => !project.readingData && !project.calculating && Probe.datasetReady(project) &&
                        JSON.stringify(measured(project.currentExperiment)) === JSON.stringify(expected),
                  5000, "The selected dataset exposes all its authored observations");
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

    function withTofNotice(load) {
        const relevant = () => Probe.rows(Session.loadWarnings).filter(row =>
            /counts? (?:per|in (?:each|the)) bin|bin counts/i.test(row.message) &&
            /divid.*(?:bin |bin-)?width/i.test(row.message));
        const before = relevant().length;
        load();
        tryVerify(() => relevant().length > before, 5000,
                  "Messages explains that the TOF intensities are bin counts divided by their bin widths");
        compare(relevant().length - before, 1, "One load adds one normalization notice to Messages");
    }

    function check_mixed_scan_notice() {
        const project = prepare();
        verify(Session.saveAs(gsasInput.project), "The mixed scan has a directory for its native copies");
        withTofNotice(() => loadWithoutAdjusting(project, () =>
            project.loadDatasets(project.currentExperiment, [gsasInput.plain, gsasInput.single], true, true)));
        const notice = Probe.rows(Session.loadWarnings).find(row =>
            /counts? (?:per|in (?:each|the)) bin|bin counts/i.test(row.message));
        verify(/uncertaint[^.]*divid[^.]*bin[- ]width/i.test(notice.message) && /data formats/i.test(notice.message),
               "The notice explains the uncertainty factor and points to the Data formats guide");
        compare(Probe.rows(project.datasets).map(row => row.file), ["00-plain.dat", "centre.xye"],
                "The copied scan exposes the plain input first and the converted GSAS input second");
        project.currentExperimentIndex = 0;
        observations(project, [[2010, 5, 1], [2030, 7, 2], [2050, 9, 3]]);
        project.currentExperimentIndex = 1;
        observations(project, gsasInput.rows);
    }

    function check_missing_bank_difc() {
        const project = prepare(false);
        const previous = project.startedDataLoad();
        const settlements = [];
        const record = (id, loaded) => settlements.push([id, loaded]);
        project.askDataLoadOptions = true;
        project.dataLoadSettled.connect(record);
        try {
            project.loadDataInto(project.currentExperiment, gsasInput.missing);
            tryVerify(() => project.startedDataLoad() > previous && project.dataLoadQuestion.active,
                      5000, "The two banks reach the measured-data question with missing calibration");
            const load = project.startedDataLoad();
            const missing = project.dataLoadQuestion.essentials.filter(value => !value.present && !value.optional);
            compare(missing.map(value => value.bank).sort(), ["bank3", "bank7"],
                    "Each detector bank has its own required calibration field");
            compare(new Set(missing.map(value => value.item)).size, 2,
                    "The two calibration controls have distinct answer keys");
            const panel = findChild(app, "dataLoad.options");
            tryVerify(() => panel?.opened, 5000, "The two missing calibrations reach the visible options window");
            const difc = {bank3: 4321.125, bank7: 5019.25};
            for (const value of missing) {
                const field = findChild(panel.contentItem, "dataLoad.essential." + value.item);
                verify(field?.visible && !field.readOnly, "The bank has its own editable DIFC input");
                field.text = String(difc[value.bank]);
            }
            MeasuredLoad.confirm(this, app);
            tryVerify(() => settlements.length === 1, 5000, "The banked load publishes one terminal result");
            compare(settlements, [[load, true]], "A single load publishes both answered bank calibrations");
            compare(project.bankLabels.length, 2, "Both detectors can be selected after entering their calibration");
            project.currentBank = 0;
            observations(project, gsasInput.rows);
            calibration(project, 152.827, difc.bank3);
            project.currentBank = 1;
            observations(project, gsasInput.otherRows);
            calibration(project, 152.827, difc.bank7);
            tryVerify(() => Probe.rows(Session.loadWarnings).some(row =>
                          /(?:angle|2θ)/i.test(row.message) && /default|152\.827/i.test(row.message)),
                      5000, "Messages explains the default angle used for missing bank geometry");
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
        withTofNotice(() => {
            loadWithoutAdjusting(project, () => project.loadDataInto(project.currentExperiment, gsasInput.single));
            observations(project, gsasInput.rows);
        });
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
        withTofNotice(() => {
            loadWithoutAdjusting(project, () => click(choice.standardButton(Dialog.Ok)));
            compare(project.datasets.count, gsasInput.good.length, "Confirming the default publishes all selected GSAS datasets");
            verify(Session.save(), "Ordinary Save records the scan started with the default choices");
        });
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

    function check_calibration_refuses_data() {
        return [{tag: "ambiguous"}, {tag: "missing"}];
    }

    function check_calibration_refuses(data) {
        const project = prepare();
        const file = gsasInput[data.tag];
        refuse(project, () => project.loadDataInto(project.currentExperiment, file), file.split("/").pop());
        verify(/load.*new experiment/i.test(project.lastError),
               "The refusal offers a way to load the file without reusing the existing calibration");
        calibration(project, 84.5, 5112.75);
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

    function check_worker_probe_data() {
        return [{tag: "plain"}, {tag: "gsas-last"}, {tag: "removed-target"}];
    }

    function check_worker_probe(data) {
        const project = prepare();
        const proof = JSON.parse(SettingsProof.fileObservation(mailbox, "worker-probe.json").text);
        const setting = data.tag === "gsas-last" ? proof.mixed : proof.plain;
        const selection = () => Probe.objectsNamed(app, "datasets.choice").find(item => item.opened);
        const removeTarget = data.tag === "removed-target";
        if (removeTarget)
            verify(project.createExperiment(), "An independent experiment remains after the target is removed");
        openPage({page: AppState.Page.Experiment, group: "experiments"});
        const events = [];
        const gsas = id => events.push(["gsas", id]);
        let completionHandled = false;
        const checked = (id, accepted) => {
            events.push(["checked", id, accepted]);
            Qt.callLater(() => completionHandled = true);
        };
        project.filesHoldGsas.connect(gsas);
        project.filesChecked.connect(checked);
        try {
            pageControl("group.experiments").askDatasets(project.currentExperiment, setting);
            if (removeTarget) {
                project.removeExperiment(project.currentExperimentIndex);
                compare(project.experimentGroups.count, 1, "The checked experiment is removed before the worker reply");
            }
            const remaining = savedState(project);
            const started = project.startedDataLoad();
            Qt.callLater(() => console.info("GSAS_CHECK_HEARTBEAT " +
                JSON.stringify({dialog: !!selection(), removed: removeTarget})));
            if (removeTarget) {
                tryVerify(() => completionHandled, 15000, "The removed target's numbered request still finishes checking");
                verify(events[0][1] > 0 && events[0][2], "The checked files are otherwise admissible");
                verify(!selection(), "A completed check cannot open choices for an experiment that has gone");
                compare(project.startedDataLoad(), started, "The stale check cannot start another measured-data load");
                compare(savedState(project), remaining, "The stale check cannot change the surviving experiment or Undo");
                return;
            }
            tryVerify(() => !!selection(), 15000, "Releasing the held file probe lets the real selection dialog open");
            const choice = selection();
            compare(choice.title, "Load " + setting.length + " datasets as", "The background check admits the full file selection");
            const copy = findChild(choice.contentItem, "datasets.copy");
            verify(copy?.visible, "The selection reaches the regular storage choice");
            const withGsas = data.tag === "gsas-last";
            compare([copy.checked, copy.enabled], withGsas ? [true, false] : [false, true],
                    "The completed check preserves the plain default and forces copy when the last file is GSAS");
            const request = events[events.length - 1]?.[1];
            verify(request > 0, "A text-file selection receives a numbered worker reply");
            compare(events, withGsas ? [["gsas", request], ["checked", request, true]] : [["checked", request, true]],
                    "The same request identifies GSAS before announcing successful completion");
            choice.reject();
        } finally {
            project.filesHoldGsas.disconnect(gsas);
            project.filesChecked.disconnect(checked);
        }
    }

    function check_fit_reopened_data() {
        return [{tag: "scan"}, {tag: "series"}];
    }

    function check_fit_reopened(data) {
        const input = JSON.parse(SettingsProof.fileObservation(mailbox, "gsas.json").text);
        const series = data.tag === "series";
        Session.closeProject();
        verify(Session.openProject(input.project), "The authored measured template opens for the GSAS fit");
        let project = Session.project;
        tryVerify(() => !project.calculating && Probe.datasetReady(project), 6000,
                  "The original measured template is ready for copying");
        loadWithoutAdjusting(project, () => {
            if (series)
                project.loadSeriesOfJointFits(project.currentExperiment, input.fitting.files, true);
            else
                project.loadDatasets(project.currentExperiment, input.fitting.files.slice(0, 2), true, true);
        });
        if (!series)
            project.analysis.fittingMode = "sequential";
        verify(Session.save(), "Ordinary Save writes the native XYE copies and scan declaration");
        Session.closeProject();
        for (const leaf of input.fitting.names)
            verify(SettingsProof.remove(mailbox, "inputs/" + leaf), "The original source is unavailable during the reopened fit");
        verify(Session.openProject(input.project), "The copied scan or series opens with its original GSAS sources gone");
        project = Session.project;
        compare(project.analysis.fittingMode, "sequential", "The reopened fit uses the recorded sequential mode");
        compare(project.series, series, "The reopened project keeps the selected fit organization");
        if (series) {
            compare(project.seriesPointCount, 2, "The two saved detector groups each keep two matching scan points");
            compare(project.bankLabels.length, 2, "The reopened joint fit exposes both saved detector banks");
        } else {
            compare(project.datasets.count, 2, "The reopened scan exposes both saved native patterns");
        }
        tryVerify(() => !project.calculating && project.fit.available, 8000,
                  "The reopened project has measured data and a fit can start");
        project.fit.start();
        tryVerify(() => !project.fit.running && project.fit.scanFitted === 2, 15000,
                  "The real fit worker produces fitted results through the later point");
        project.currentExperimentIndex = 1;
        for (let bank = 0; bank < (series ? 2 : 1); ++bank) {
            if (series)
                project.currentBank = bank;
            observations(project, input.fitting.later[bank]);
            // With only the constant background free, inverse-variance weights are 1, 1/4, 1, 1/4.
            const mean = bank === 0 ? 12.2 : 22.2;
            const fittedConstant = () => Probe.rows(project.currentExperiment.backgroundTerms)
                .find(term => term.order === 0)?.coef.value;
            tryVerify(() => Math.abs(fittedConstant() - mean) < 1e-6, 5000,
                      "The later fit uses the hand-calculated inverse-variance weighted mean");
        }
    }

}
