// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad
import "SaveOutcome.js" as SaveOutcome

ExperimentWorkflowSession {
    property var gsasInput

    function prepare(supplied = true, structure = null) {
        resetProject(false);
        const record = SettingsProof.fileObservation(mailbox, "gsas.json");
        verify(record.exists, "The GSAS load uses independently authored detector files");
        gsasInput = JSON.parse(record.text);
        const project = Session.project;
        if (structure !== null)
            verify(project.loadStructure(structure), "The measured fit has a valid independent crystal structure");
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
        SaveOutcome.verifySave(this, Session, () => Session.saveAs(gsasInput.project),
                               "The mixed scan has a directory for its native copies");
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
            const missing = project.dataLoadQuestion.essentials.filter(value =>
                value.name === "instrument.calib_d_to_tof_linear" && !value.optional);
            compare(missing.map(value => value.bank).sort(), ["bank3", "bank7"],
                    "Each detector bank has its own required calibration field");
            compare(new Set(missing.map(value => value.item)).size, 2,
                    "The two calibration controls have distinct answer keys");
            let panel;
            tryVerify(() => {
                settle();
                panel = findChild(app, "dataLoad.options");
                return panel?.opened;
            }, 5000, "The two missing calibrations reach the visible options window");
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
            // The former default was 152.827°. A file without geometry now starts each bank at 90°.
            calibration(project, 90, difc.bank3);
            project.currentBank = 1;
            observations(project, gsasInput.otherRows);
            calibration(project, 90, difc.bank7);
            tryVerify(() => Probe.rows(Session.loadWarnings).some(row =>
                          /No detector angle.*90°.*set it in the Instrument group/i.test(row.message)),
                      5000, "Messages identifies the starting angle and tells the user where to set it");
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
        SaveOutcome.verifySave(this, Session, () => Session.saveAs(gsasInput.project),
                               "The initial project has a native data directory");
        refuse(project, () => project.loadDatasets(project.currentExperiment, [gsasInput.single], true, false),
               "centre.gss");
        verify(/copy data into the project/i.test(project.lastError),
               "The refusal names the action that loads the GSAS observations into the project");
    }

    function check_bad_middle() {
        const project = prepare();
        SaveOutcome.verifySave(this, Session, () => Session.saveAs(gsasInput.project),
                               "The initial project has a native data directory");
        refuse(project, () => project.loadDatasets(project.currentExperiment, gsasInput.bad, true, true),
               "broken.gss");
    }

    function check_copy_scan() {
        const project = prepare();
        SaveOutcome.verifySave(this, Session, () => Session.saveAs(gsasInput.project),
                               "The initial project has a native data directory");
        loadWithoutAdjusting(project, () => project.loadDatasets(project.currentExperiment, gsasInput.good, true, true));
        tryCompare(project, "scan", true, 5000, "The complete batch creates a sequential scan");
        compare(project.datasets.count, gsasInput.good.length, "Each selected GSAS file becomes one dataset");
        SaveOutcome.verifySave(this, Session, () => Session.save(),
                               "Ordinary Save records the scan with its copied observations");
    }

    function check_zero_count_cannot_measure_bank() {
        const fixture = JSON.parse(SettingsProof.fileObservation(mailbox, "gsas-zero-count.json").text);
        Session.closeProject();
        verify(Session.openProject(fixture.project), "The authored fit template opens before the GSAS copy");
        const project = Session.project;
        compare(project.experiments.count, fixture.banked ? 2 : 1,
            "The load starts with the intended number of calibrated detectors");
        tryVerify(() => !project.calculating && project.readyForEdit(), 8000,
            "The opening calculation settles before loading the GSAS files");
        project.askDataLoadOptions = true;
        const state = () => [savedState(project), parameters(project.currentExperiment)];
        const before = state();
        const settlements = [];
        const record = (id, loaded) => settlements.push([id, loaded]);
        project.dataLoadSettled.connect(record);
        let accepted = false;
        try {
            const started = fixture.banked
                ? project.loadSeriesOfJointFits(project.currentExperiment, fixture.files, true)
                : project.loadDatasets(project.currentExperiment, fixture.files, true, true);
            if (started) {
                tryVerify(() => settlements.length > 0 || project.dataLoadQuestion.active, 10000,
                    "The actual GSAS copy reaches a load decision");
                if (project.dataLoadQuestion.active) {
                    const essentials = project.dataLoadQuestion.essentials
                        .filter(value => value.source === "" && value.present)
                        .map(value => project.dataLoadAnswer(value.item, value.value));
                    verify(project.applyDataLoad(essentials, false, false, false),
                        "The copy keeps the authored calibration and model parameters");
                }
                tryVerify(() => settlements.length === 1, 10000, "The copy request publishes one terminal receipt");
                accepted = settlements[0][1];
            }
        } finally {
            project.dataLoadSettled.disconnect(record);
        }
        if (fixture.control) {
            verify(accepted, "A GSAS bank with one measured positive count is admitted: " + project.lastError);
            if (fixture.banked)
                project.currentBank = 0;
            observations(project, fixture.positiveRows);
            if (!fixture.reread)
                return;
            const reopened = fitZeroCountCopies(project, fixture);
            compare(reopened.fit.scanFitted, 2, "The actual scan fit uses both copied detector files");
            reopened.currentExperimentIndex = 1;
            observations(reopened, fixture.laterRows);
            const constant = () => Probe.rows(reopened.currentExperiment.backgroundTerms)
                .find(term => term.order === 0)?.coef.value;
            tryVerify(() => Math.abs(constant() - fixture.laterMean) < 1e-6, 5000,
                "The reread fits the authored weighted mean without weighting either dead count of 80");
            return;
        }
        // A bank of zero counts is shown and named, and never fitted; the other files are.
        verify(accepted, "A GSAS bank of zero counts is loaded: " + project.lastError);
        compare(project.datasets.count, 2, "Every copied file is a dataset");
        const notes = Probe.rows(Session.loadWarnings).map(row => row.message);
        if (fixture.badPoint === 0)  // the load reads the first file; the fit names a later one in the scan's notes
            verify(notes.some(text => text.startsWith(fixture.leaf + ".") && text.includes("every count is zero, so the points are shown and no fit uses them")),
                   "The load names the file of zero counts: " + JSON.stringify(notes));
        const shows = shown => {
            for (const index of [fixture.badPoint, 1 - fixture.badPoint]) {
                shown.currentExperimentIndex = index;
                if (fixture.banked)
                    shown.currentBank = 0;
                observations(shown, index === fixture.badPoint ? fixture.zeroRows : fixture.healthyRows);
            }
        };
        shows(project);
        const reopened = fitZeroCountCopies(project, fixture);
        compare(reopened.fit.outcome, "success", "The scan fits its other file: " + reopened.lastError);
        compare(reopened.fit.scanFitted, 1, "The file of zero counts is not among the fitted ones");
        shows(reopened);

        // Alone it is refused at Fit, and nothing is changed; a joint scan leaves its position out and fits the other.
        reopened.currentExperimentIndex = fixture.badPoint;
        tryVerify(() => !reopened.calculating && reopened.readyForEdit() && Probe.datasetReady(reopened), 8000,
            "The file of zero counts is shown before the mode is changed");
        const mode = fixture.banked ? "joint" : "single";
        reopened.analysis.fittingMode = mode;
        compare(reopened.analysis.fittingMode, mode, "The project takes the mode of one fit");
        tryVerify(() => !reopened.calculating && reopened.readyForEdit() && Probe.datasetReady(reopened) && reopened.fit.available, 8000,
            "The file of zero counts is ready for a fit of its own");
        if (fixture.banked) {
            let ended = 0;
            const count = () => ended += reopened.fit.running ? 0 : 1;
            reopened.fit.runningChanged.connect(count);
            try {
                reopened.fit.start();
                tryVerify(() => ended > 0 && !reopened.fit.running, 15000, "The joint fit of the scan ends");
            } finally {
                reopened.fit.runningChanged.disconnect(count);
            }
            compare(reopened.fit.outcome, "success", "The joint fit leaves the position of zero counts out: " + reopened.lastError);
            compare(reopened.fit.scanFitted, 1, "The joint fit uses the other position");
            return;
        }
        const values = JSON.stringify(parameters(reopened.currentExperiment));
        let refusal = "";
        const hear = message => refusal = message;
        reopened.fit.refused.connect(hear);
        try {
            reopened.fit.start();
            tryVerify(() => !reopened.fit.running && refusal !== "", 8000, "The fit of zero counts is refused");
        } finally {
            reopened.fit.refused.disconnect(hear);
        }
        verify(/every count of '.+' is zero, so there is nothing to fit/.test(refusal), "The refusal says why: " + refusal);
        compare(JSON.stringify(parameters(reopened.currentExperiment)), values, "The refused fit changes no value");
    }

    function fitZeroCountCopies(project, fixture) {
        project.currentExperimentIndex = 0;
        tryVerify(() => project.currentExperimentIndex === 0 && project.readyForEdit(), 8000,
                  "The copied scan template finishes loading before changing the fitting mode");
        project.analysis.fittingMode = "sequential";
        compare(project.analysis.fittingMode, "sequential", "The copied scan accepts the Sequential mode");
        tryVerify(() => !project.calculating && project.readyForEdit(), 8000,
            "The copied scan and the selected fitting mode settle before Save");
        const constant = Probe.rows(project.currentExperiment.backgroundTerms).find(term => term.order === 0)?.coef;
        verify(constant !== undefined && constant !== null, "The copied scan template has an authored constant to fit");
        if (!constant.free)
            verify(project.setParametersFree([constant], true), "The copied scan template can fit its constant");
        tryVerify(() => !project.calculating && project.readyForEdit(), 8000,
            "The scan template's free constant settles before Save");
        const saved = Session.save();
        verify(saved || Session.saveGoesOn(), "Ordinary Save can record the copied detector files: " + Session.lastError);
        tryVerify(() => !Session.saveGoesOn() && !project.modified, 8000,
            "Ordinary Save finishes writing the copied detector files and their scan declaration");
        Session.closeProject();
        for (const leaf of fixture.names)
            verify(SettingsProof.remove(mailbox, leaf), "The original GSAS file is absent during the fit reread: " + leaf);
        verify(Session.openProject(fixture.project), "The saved detector copies reopen through the ordinary project reader");
        const reopened = Session.project;
        tryVerify(() => !reopened.calculating && reopened.fit.available, 8000,
            "The reopened scan is ready for its real fit: " + reopened.fit.unavailableReason);
        reopened.fit.start();
        tryVerify(() => !reopened.fit.running && reopened.fit.outcome !== "", 15000,
            "The real fit reaches a terminal result after rereading the copied data");
        return reopened;
    }

    function check_plain_duplicate_fit() {
        const fixture = JSON.parse(SettingsProof.fileObservation(mailbox, "duplicate-fit.json").text);
        Session.closeProject();
        verify(Session.openProject(fixture.project), "The authored constant-background fit template opens");
        const project = Session.project;
        tryVerify(() => !project.calculating && project.readyForEdit(), 8000,
            "The template settles before loading duplicate observations");
        loadWithoutAdjusting(project, () => project.loadDataInto(project.currentExperiment, fixture.source));
        const constant = () => Probe.rows(project.currentExperiment.backgroundTerms).find(term => term.order === 0)?.coef;
        tryVerify(() => !project.calculating && project.readyForEdit(), 8000,
            "The copied plain pattern settles with its original fit settings");
        verify(constant()?.free === true, "The authored constant is free for the actual fit");
        tryCompare(project.fit, "available", true, 8000, "The copied pattern is ready for a single fit");
        project.fit.start();
        tryVerify(() => !project.fit.running && project.fit.outcome !== "", 15000,
            "The ordinary fit reaches a terminal result");
        compare(project.fit.outcome, "success", "Fitting the measured duplicate rows succeeds: " + project.lastError);
        tryVerify(() => Math.abs(constant()?.value - fixture.mean) < 1e-6, 5000,
            "Only the measured retained rows enter the fit, so the fitted constant is " + fixture.mean
            + "; observed " + constant()?.value);
        observations(project, fixture.rows);
    }

    function check_powder_reader_weights() {
        const fixture = JSON.parse(SettingsProof.fileObservation(mailbox, "powder-reader.json").text);
        Session.closeProject();
        verify(Session.openProject(fixture.direct ? fixture.source : fixture.project),
            "The ordinary project reader opens the authored source or the calibrated template: " + Session.lastError);
        const project = Session.project;
        if (!fixture.direct) {
            tryVerify(() => !project.calculating && project.readyForEdit(), 8000,
                "The template is ready for the powder reader's actual Load data route");
            loadWithoutAdjusting(project, () => project.loadDataInto(project.currentExperiment, fixture.source));
        }
        project.currentExperimentIndex = 0;
        observations(project, fixture.rows);
        const pattern = project.currentExperiment.pattern;
        tryVerify(() => Probe.rows(pattern).some(row => row.calcStatus === "incl"), 8000,
            "The measured observations reach the calculated pattern");
        const fitted = Probe.rows(pattern).filter(row => row.calcStatus === "incl" && Number.isFinite(row.intensityCalc))
            .map(row => row.x);
        compare(fitted, fixture.rows.filter(row => row[0] !== fixture.dead).map(row => row[0]),
            "Every measured neighbour enters the calculation and the authored dead detector row stays out");
        if (fixture.zeroWeightRegion) {
            const ranges = Probe.rows(project.currentExperiment.excludedRegions);
            verify(ranges.some(row => row.start <= fixture.dead && row.end >= fixture.dead),
                "The GSAS-II inverse-weight mask remains a reversible region with its specified positive placeholder");
        }
    }

    function check_dialog_default_copies() {
        const project = prepare();
        SaveOutcome.verifySave(this, Session, () => Session.saveAs(gsasInput.project),
                               "The large selection has a native project to hold its copies");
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
            SaveOutcome.verifySave(this, Session, () => Session.save(),
                                   "Ordinary Save records the scan started with the default choices");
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
        loadWithoutAdjusting(project, () => {
            project.loadDataInto(project.currentExperiment, gsasInput.replacement);
            const asked = () => Probe.objectsNamed(app, "datasets.replaceData").find(question => question.opened);
            tryVerify(() => {
                settle();
                return asked() !== undefined;
            }, 5000, "ADR-0149: loading over measured data asks first");
            MeasuredLoad.answerOneWay(this, asked(), true);
        });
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

    function check_background_replacement_data() {
        return ["bank-2", "no-match"].map(tag => ({tag}));
    }
    function check_background_replacement(data) {
        const project = prepare();
        const original = project.currentExperiment;
        original.name = "detector";
        original.backgroundEstimateMode = "manual";
        original.backgroundEstimateUseModel = "ignore";
        MeasuredLoad.run(this, app, project, () => project.loadDataInto(original, gsasInput.plain));
        const old = project.currentExperiment;
        compare(old.backgroundEstimateUseModel, "ignore", "An estimate from the observed counts alone needs no explanatory suffix");
        compare(old.instrument.parameterNamed("calib_d_to_tof_linear").value, 5112.75,
                "The old plain dataset has a known DIFC and no GSAS bank number");
        const oldBackground = Probe.rows(old.background).map(row => row.intensity.value);
        verify(oldBackground.length > 0, "The old dataset holds a background that the load can replace");
        const backgroundMessages = () => Probe.rows(Session.loadWarnings).map(row => row.message).filter(text =>
            text.startsWith("Loading new data replaced the background") || /^Background of .* estimated automatically/.test(text));
        const start = backgroundMessages().length;
        MeasuredLoad.run(this, app, project, () => {
            project.loadDataInto(old, gsasInput.backgroundBanks[data.tag]);
            const asked = () => Probe.objectsNamed(app, "datasets.replaceData").find(question => question.opened);
            tryVerify(() => { settle(); return asked() !== undefined; }, 5000,
                      "Replacing the old measurements asks for consent");
            MeasuredLoad.answerOneWay(this, asked(), true);
        });
        const matched = data.tag === "bank-2";
        compare(project.bankLabels.length, 2, "Both new banks arrive in the same detector group");
        for (let bank = 0; bank < 2; ++bank) {
            project.currentBank = bank;
            const experiment = project.currentExperiment;
            compare(experiment.name, "detector_bank" + (bank + 1), "Each named detector is published");
            compare(experiment.instrument.parameterNamed("calib_d_to_tof_linear").value,
                    bank === 0 ? 4321.125 : matched ? 5112.75 : 8000,
                    "Only the matching second bank keeps the old detector calibration");
            const estimated = Probe.rows(experiment.background).map(row => row.intensity.value);
            verify(estimated.length > 0 && JSON.stringify(estimated) !== JSON.stringify(oldBackground),
                   "Each loaded detector gets a distinct estimated background");
        }
        compare(backgroundMessages().slice(start), [
            "Background of detector_bank1 estimated automatically",
            matched ? "Loading new data replaced the background for detector_bank2."
                    : "Background of detector_bank2 estimated automatically"
        ], "The replacement notice applies only to the detector continuing the old dataset");
    }

    function check_calibration_refuses_data() {
        return [{tag: "ambiguous"}, {tag: "missing"}];
    }

    function check_calibration_refuses(data) {
        const project = prepare();
        const file = gsasInput[data.tag];
        refuse(project, () => project.loadDataInto(project.currentExperiment, file), file.split("/").pop());
        verify(/new experiment.*\bload|\bload.*new experiment/i.test(project.lastError),
               "The refusal offers a way to load the file without reusing the existing calibration: " + project.lastError);
        calibration(project, 84.5, 5112.75);
    }

    function check_temperature_scan() {
        const project = prepare();
        SaveOutcome.verifySave(this, Session, () => Session.saveAs(gsasInput.project),
                               "The temperature scan has a directory for native copies");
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
            tryVerify(() => {
                settle();
                return !!selection();
            }, 15000, "Releasing the held file probe lets the real selection dialog open");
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

    function check_batch_difc_identity_data() {
        return [{tag: "two-gsas"}, {tag: "with-text"}];
    }

    function check_batch_difc_identity(data) {
        const project = prepare(false);
        const sources = gsasInput.selection;
        const before = project.experiments.count;
        const beforeGroups = project.experimentGroups.count;
        const previous = project.startedDataLoad();
        const settlements = [];
        const record = (id, loaded) => settlements.push([id, loaded]);
        project.askDataLoadOptions = true;
        project.dataLoadSettled.connect(record);
        try {
            openPage({page: AppState.Page.Experiment, group: "experiments"});
            pageControl("group.experiments").askDatasets(project.currentExperiment, sources.map(source => source.url));
            const dialog = () => Probe.objectsNamed(app, "datasets.choice").find(item => item.opened);
            tryVerify(() => {
                settle();
                return !!dialog();
            }, 8000, "The selected GSAS and text files reach the normal organization choice");
            compare(dialog().asScan, false, "Two selected files default to separate experiments");
            click(dialog().standardButton(Dialog.Ok));

            let panel;
            tryVerify(() => {
                settle();
                panel = findChild(app, "dataLoad.options");
                return panel?.opened && project.startedDataLoad() !== previous;
            }, 8000, "The separate experiments reach the normal calibration question");
            const label = Session.label("instrument.calib_d_to_tof_linear");
            const title = field => field.parameter.shortPrettyName;
            const fields = panel.essentials.map(value =>
                findChild(panel.contentItem, "dataLoad.essential." + value.item)).filter(field =>
                field?.visible && !field.readOnly && title(field).includes(label));
            compare(fields.length, 2, "Two missing DIFCs yield two visible editable fields");
            for (const [index, source] of sources.entries()) {
                const plain = data.tag === "with-text" && index === 1;
                const field = fields.find(input => plain ? title(input) === label :
                    title(input).includes(source.file) && /\bbank\s*0*1\b/i.test(title(input)));
                verify(field !== undefined, "Each DIFC input identifies its file and bank, or stays general for plain text");
                field.text = String(source.banks[0].difc);
            }
            const request = project.startedDataLoad();
            MeasuredLoad.confirm(this, app);
            tryVerify(() => settlements.length === 1, 10000, "The joint selection reaches a single terminal result");
            compare(settlements, [[request, true]], "The distinct answers are admitted together");
            compare(project.experimentGroups.count, beforeGroups + sources.length,
                    "Each selected file is published as its own experiment group");
            const expected = [].concat(...Array.from(sources, source => source.banks.map(bank => ({rows: bank.rows, difc: bank.difc, file: source.file}))));
            compare(project.experiments.count, before + expected.length,
                    "The published runs contain every authored detector exactly once");
            for (let index = before; index < project.experiments.count; ++index) {
                project.currentExperimentIndex = index;
                let entry = -1;
                tryVerify(() => {
                    const experiment = project.currentExperiment;
                    const x = measured(experiment)[0]?.[0];
                    entry = expected.findIndex(bank => bank.file === experiment.dataFile && bank.rows[0][0] === x);
                    return entry >= 0;
                }, 5000, "The published detector is identified by its source file and measured axis");
                const experiment = project.currentExperiment;
                const bank = expected.splice(entry, 1)[0];
                observations(project, bank.rows);
                compare(experiment.instrument.parameterNamed("calib_d_to_tof_linear").value, bank.difc,
                        "The detector keeps its own entered DIFC or the calibration written in its header");
            }
            compare(expected.length, 0, "Every individual answer is checked on the detector that uses it");
        } finally {
            project.dataLoadSettled.disconnect(record);
        }
    }

    function check_bank_local_exclusions() {
        const silicon = Probe.repoUrl("tests/fixtures/c12_t3_space_group_code/si_origin_2.edi");
        const project = prepare(false, silicon);
        project.askDataLoadOptions = true;
        MeasuredLoad.run(this, app, project, () => {
            verify(project.loadDataInto(project.currentExperiment, gsasInput.noisyFile),
                   "The ordinary measured-data route opens a two-bank file");
            let panel;
            tryVerify(() => {
                settle();
                panel = findChild(app, "dataLoad.options");
                return panel?.opened || project.lastError !== "";
            }, 8000, "Both detectors reach the normal measured-data options window");
            verify(panel?.opened, "The two banks are admitted before applying the defaults: " + project.lastError);
            for (const name of ["excludedRegions", "background", "scale"]) {
                const option = findChild(panel.contentItem, "dataLoad." + name);
                verify(option?.visible && option.checked, "Every normal automatic option remains checked");
            }
        });
        compare(project.bankLabels.length, 2, "The shared source provides two selectable detectors");

        const coefficients = [];
        const publishedRanges = [];
        for (let index = 0; index < 2; ++index) {
            project.currentBank = index;
            const expected = gsasInput.noisyBanks[index];
            observations(project, expected.rows);
            const experiment = project.currentExperiment;
            publishedRanges.push(Probe.rows(experiment.excludedRegions).map(row => [Number(row.start), Number(row.end)]));

            // Fit a constant against the published ranges. Its independently
            // known mean changes if the clean tail from the other bank is lost.
            verify(experiment.scale !== null, "Each detector has the template's valid crystal structure");
            experiment.scale.value = 0;
            experiment.scale.free = false;
            experiment.backgroundEstimateMode = "manual";
            experiment.backgroundType = "polynomial";
            const terms = experiment.backgroundTerms;
            const original = Probe.rows(terms);
            for (let row = original.length - 1; row >= 0; --row)
                if (original[row].order !== 0)
                    terms.remove(row);
            if (terms.count === 0)
                terms.append();
            const constant = Probe.rows(terms)[0];
            verify(terms.count === 1 && constant?.order === 0, "Only the constant background is available to fit");
            constant.coef.value = 50;
            coefficients.push(constant.coef);
        }
        verify(project.setParametersFree(coefficients, true), "Both independent bank constants are free for the joint fit");
        project.analysis.fittingMode = "joint";
        tryVerify(() => !project.calculating && project.fit.available, 8000,
                  "Both detector patterns are ready for the real joint fit");
        project.fit.start();
        tryVerify(() => !project.fit.running && project.fit.outcome !== "", 15000,
                  "The real joint fit reaches a terminal result");
        compare(project.fit.outcome, "success", "Both bank backgrounds converge in the joint fit: " + project.lastError);

        for (let index = 0; index < 2; ++index) {
            project.currentBank = index;
            const expected = gsasInput.noisyBanks[index];
            observations(project, expected.rows);
            const pattern = project.currentExperiment.pattern;
            tryVerify(() => !pattern.stale && Probe.rows(pattern).some(row => row.calcStatus === "incl"),
                      5000, "The completed fit publishes point membership for the selected detector");
            const used = Probe.rows(pattern).filter(row => row.calcStatus === "incl" &&
                         Number.isFinite(row.intensityCalc)).map(row => row.x);
            compare(used, expected.included, "The real fit uses exactly the points outside this detector's own exclusion");
            // Constant sigma over the included bins of a bank makes the optimum its arithmetic mean.
            const mean = (40 * 100 + 12 * 110) / 52 * (index + 1);
            const fitted = Probe.rows(project.currentExperiment.backgroundTerms)[0].coef.value;
            verify(Math.abs(fitted - mean) < 1e-5, "The fitted background agrees with the hand-calculated mean of the included bins");
            compare(publishedRanges[index], [expected.excluded],
                    "The detector retains only the noisy end found in its own pattern");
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
        // Only a scan used to need a mode selection. Both organizations now load in Single.
        compare(project.analysis.fittingMode, "single", "The loaded observations leave Analysis in Single");
        project.analysis.fittingMode = "sequential";
        SaveOutcome.verifySave(this, Session, () => Session.save(),
                               "Ordinary Save writes the native XYE copies and scan declaration");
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
