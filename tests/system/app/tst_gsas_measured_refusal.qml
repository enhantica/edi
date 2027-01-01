// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/MeasuredLoad.js" as MeasuredLoad
import "../../unit/app/SaveOutcome.js" as SaveOutcome
import "../../unit/app/UiInteraction.js" as Ui

TestCase {
    id: test
    name: "GsasMeasuredRefusal"
    when: windowShown
    property var app
    property bool oldAsk

    Component { id: window; Main { width: 1300; height: 900; visible: true } }

    function fixture() {
        return JSON.parse(Probe.readReferenceFile("gsas.json"));
    }

    function init() {
        oldAsk = Preferences.askDataLoadOptions;
        Preferences.askDataLoadOptions = true;
        const template = FixedExamples.fixtureSource("pd-neut-tof_cecoal-polaris");
        verify(Session.openProject(SettingsProof.copyProject(template)),
               "The ordinary measured-data route starts in a saved TOF project");
        app = window.createObject(null);
        verify(app !== null, "The refusal is displayed by the production window");
        tryVerify(() => app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted &&
                  !Session.project.calculating && Probe.datasetReady(Session.project),
                  10000, "The original experiment is ready before the measured-data request");
    }

    function cleanup() {
        Session.closeProject();
        if (app) {
            app.close();
            app.destroy();
        }
        Preferences.askDataLoadOptions = oldAsk;
    }

    function pattern() {
        return Probe.rows(Session.project.currentExperiment.pattern)
                    .filter(row => Number.isFinite(row.intensityMeas))
                    .map(row => [row.x, row.intensityMeas, row.intensityMeasSu]);
    }

    function test_copies_gsas_data() {
        // Several banks without a DIFC replace no calibrated experiment (test_refuses_banks_without_a_calibration).
        return [].concat(...Object.keys(fixture().banks).map(name => [false, true].map(multiple => ({
            tag: name + (multiple ? "-separate" : "-single"), name, multiple
        })))).filter(data => data.multiple || data.name.startsWith("1-"));
    }

    function test_refuses_banks_without_a_calibration_data() {
        return ["2-banks.gss", "2-banks.dat"].map(tag => ({tag}));
    }

    function test_refuses_banks_without_a_calibration(data) {
        refuses(project => project.loadDataInto(project.currentExperiment, fixture().banks[data.tag]), message => {
            named(message, data.tag);
            verify(/2 detector banks/i.test(message) && /\bDIFC\b/.test(message) && /new experiment/i.test(message),
                   "ADR-0136: the file does not show which bank the calibration is for, and the way out is named: " + message);
        });
    }

    function test_scan_keeps_a_small_uncertainty() {
        const input = fixture();
        const project = Session.project;
        MeasuredLoad.run(test, null, project, () => {
            project.loadDatasets(project.currentExperiment, [input.plain, input.invalid["tiny.gss"]], true, true);
            MeasuredLoad.answerOneWay(test, replacementQuestion(), true);
        });
        verify(project.scan && project.experiments.count === 2, "The plain and the GSAS file form one scan");
        project.currentExperimentIndex = 1;
        const [first, second, last] = input.normalized[0];
        // 0.0004 counts in a bin of 8 us. ADR-0126 leaves out an uncertainty below 1/100000 of the others, not this one.
        checkPattern([first, second, [last[0], last[1], 0.0004 / 8]]);
    }

    function checkPattern(expected) {
        tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project) &&
                        JSON.stringify(pattern()) === JSON.stringify(expected),
                  8000, "The selected measured pattern has the authored centre, intensity and uncertainty");
    }

    function replacementQuestion() {
        return findChild(app, "datasets.replaceData") ?? findChild(app, "datasets.replaceScan");
    }

    function test_copies_gsas(data) {
        const input = fixture();
        const project = Session.project;
        const before = project.experimentGroups.count;
        const file = input.banks[data.name];
        const banks = Number(data.name.split("-")[0]);
        MeasuredLoad.run(test, null, project, () => {
            if (data.multiple) {
                project.loadDatasets(project.currentExperiment, [input.plain, file], false, true);
                MeasuredLoad.answerOneWay(test, replacementQuestion(), true);
            } else {
                project.loadDataInto(project.currentExperiment, file);
                MeasuredLoad.answerOneWay(test, replacementQuestion(), true);
                const dialog = findChild(app, "dataLoad.options");
                tryVerify(() => dialog?.opened, 8000, "The local GSAS load reaches measured-data options");
                const copy = findChild(dialog.contentItem, "dataLoad.copy");
                verify(!copy || !copy.visible, "A single local GSAS file offers no copy or link choice");
            }
        });
        compare(project.experimentGroups.count, before + (data.multiple ? 2 : 0),
                "A GSAS file contributes one experiment regardless of bank count");
        if (data.multiple) {
            // Files loaded together that state no angle and no conversion stand by their names (edi ADR-0134):
            // "1-banks" before "plain". A file of several banks keeps its place.
            const plainAt = before + (banks === 1 ? 1 : 0);
            project.currentExperimentGroup = plainAt;
            checkPattern(input.rows);
            project.currentExperimentGroup = 2 * before + 1 - plainAt;
        }
        if (banks > 1) {
            compare(project.datasets.count, 1, "A banked GSAS measurement has one dataset within the experiment");
            compare(project.bankLabels.length, banks, "All GSAS detector banks are selectable in that one experiment");
        }
        for (let bank = 0; bank < banks; ++bank) {
            if (banks > 1)
                project.currentBank = bank;
            checkPattern(input.normalized[bank]);
        }
    }

    function refuses(start, checkReason) {
        const project = Session.project;
        const before = [pattern(), project.currentExperiment.text.inputText, project.experiments.count,
                        project.scan, project.canUndo, project.modified];
        const error = findChild(app, "refusal.dialog");
        const options = findChild(app, "dataLoad.options");
        start(project);
        const replacement = replacementQuestion();
        if (replacement)
            MeasuredLoad.answerOneWay(test, replacement, true);
        tryVerify(() => (error && error.opened) || (options && options.opened) ||
                       project.scan !== before[3] || project.experiments.count !== before[2],
                  8000, "The measured-data workflow returns a visible result for the input");
        if (options && options.opened) {
            project.applyDataLoadDefaults();
            tryVerify(() => error && error.opened, 8000,
                      "Confirming the measured-data question refuses the unsupported input");
        }
        verify(error && error.opened, "The unsupported input opens the real refusal dialog");
        checkReason(error.message);
        compare([pattern(), project.currentExperiment.text.inputText, project.experiments.count,
                 project.scan, project.canUndo, project.modified], before,
                "The refused request leaves the experiment, measured data, scan, and Undo history unchanged");
    }

    function named(message, leaf) {
        verify(message.includes(leaf), "The refusal names the measured input " + leaf + ": " + message);
    }

    function test_refuses_unsupported_gsas_data() {
        return ["unsupported-single", "unsupported-separate", "truncated", "ralf-cw", "slog-cw"]
               .map(tag => ({tag}));
    }

    function test_refuses_unsupported_gsas(data) {
        const input = fixture();
        const project = Session.project;
        const inactive = data.tag.endsWith("-cw");
        const file = data.tag === "ralf-cw" ? input.banks["1-banks.dat"] :
                     data.tag === "slog-cw" ? input.invalid["logarithmic.gss"] :
                     data.tag === "truncated" ? input.invalid["truncated.gss"] : input.invalid["unsupported.gss"];
        if (inactive) {
            verify(project.setNewExperimentType("beamMode", "constant wavelength") && project.createExperiment(),
                   "The TOF witness is deliberately opened in a constant-wavelength powder experiment");
            tryVerify(() => !project.calculating && Probe.datasetReady(project), 8000,
                      "The constant-wavelength target is ready before the TOF file is selected");
        }
        refuses(target => {
            if (data.tag === "unsupported-separate")
                target.loadDatasets(target.currentExperiment, [input.plain, file], false, true);
            else
                target.loadDataInto(target.currentExperiment, file);
        }, message => {
            named(message, file.split("/").pop());
            if (inactive) {
                verify(/time.of.flight/i.test(message) && /constant.wavelength/i.test(message),
                       "The refusal explains the mismatch between the measured and selected beam modes: " + message);
            } else if (data.tag === "truncated") {
                verify(/(?:truncated|incomplete)/i.test(message) && /\b4\b/.test(message) && /\b9\b/.test(message),
                       "The refusal gives both the available and expected point counts: " + message);
            } else {
                verify(/LOG6/i.test(message) && /\b(export|convert)\b/i.test(message) &&
                       /\bbanks?\b/i.test(message) && /\b(x\W+y|three columns|3 columns)\b/i.test(message) &&
                       /\b(s\.?\s*u\.?|sigma|uncertaint\w*)\b/i.test(message) &&
                       /(?:\bper\s+|\/\s*)(?:microseconds?|[µμu]s)\b/i.test(message),
                       "The unsupported format is identified and the user can export usable per-bank columns: " + message);
            }
        });
    }

    function test_refuses_non_template_members_data() {
        return ["folder-linked", "folder-copied", "scan-banks", "crystal-dat", "crystal-h5"]
                   .map(tag => ({tag}));
    }

    function test_refuses_non_template_members(data) {
        const input = fixture();
        const project = Session.project;
        const crystal = data.tag.startsWith("crystal");
        const folder = data.tag.startsWith("folder");
        const file = crystal ? input.crystal[data.tag === "crystal-h5" ? 1 : 0] :
                     folder ? input.folder + "/03-gsas.gsa" :
                     input.banks["2-banks.gss"];
        if (crystal) {
            verify(project.setNewExperimentType("sampleForm", "single crystal") && project.createExperiment(),
                   "The packed GSAS witness enters the actual single-crystal load route");
            tryVerify(() => !project.calculating &&
                          project.currentExperiment.sampleForm === ExperimentViewModel.SingleCrystal,
                      8000, "The single-crystal experiment is ready before attempting to load reflections");
        }
        refuses(target => {
            if (crystal)
                target.loadDataInto(target.currentExperiment, file);
            else if (folder) {
                // Formerly the folder implied Scan. The current path lists it, then requests Scan.
                const experiment = target.currentExperiment;
                let members;
                const listed = (owner, paths) => {
                    if (owner === experiment)
                        members = Array.from(paths);
                };
                target.datasetFolderListed.connect(listed);
                try {
                    target.listDatasetFolder(experiment, input.folder);
                    tryVerify(() => members !== undefined, 6000, "The mixed folder reports its measured files");
                } finally {
                    target.datasetFolderListed.disconnect(listed);
                }
                target.loadDatasets(experiment, members, true, data.tag === "folder-copied");
            }
            else
                target.loadDatasets(target.currentExperiment, [input.plain, file], true, true);
        }, message => {
            named(message, file.split("/").pop());
            if (crystal) {
                verify(/powder patterns.*reflections/i.test(message),
                       "GSAS powder measurements are distinguished from single-crystal reflections: " + message);
            } else if (folder) {
                verify(/GSAS/i.test(message) && /\.dat/i.test(message) &&
                       /move|separate experiments/i.test(message),
                       "The explicitly chosen mixed scan explains which files must be separated: " + message);
            } else {
                verify(/2 detector banks.*one pattern/i.test(message) && /separate experiments/i.test(message),
                       "The scan explains its restriction and proposes loading separate experiments: " + message);
            }
        });
    }

    function chooseFolderScan(project, folder) {
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        project.listDatasetFolder(project.currentExperiment, folder);
        let choice;
        tryVerify(() => {
            choice = Probe.objectsNamed(app, "datasets.choice").find(popup => popup.opened);
            return choice !== undefined;
        }, 8000, "The listed folder opens the shared dataset organization dialog");
        const scan = findChild(choice.contentItem, "datasets.scan");
        verify(scan?.visible && scan.enabled, "The listed folder offers a scan organization");
        mouseClick(scan, scan.width / 2, scan.height / 2);
        verify(scan.checked, "Pointer input selects the scan");
        const ok = choice.standardButton(Dialog.Ok);
        verify(ok?.enabled, "The chosen scan can be confirmed");
        mouseClick(ok, ok.width / 2, ok.height / 2);
    }

    function test_copies_folder_scan_and_joint_series_data() {
        return ["folder", "raw-folder", "scan", "joint"].map(tag => ({tag}));
    }

    function test_copies_folder_scan_and_joint_series(data) {
        const input = fixture();
        const project = Session.project;
        const joint = data.tag === "joint";
        MeasuredLoad.run(test, app, project, () => {
            if (joint)
                project.loadSeriesOfJointFits(project.currentExperiment, input.joint, true);
            else if (data.tag.endsWith("folder"))
                // Folder loading formerly made a scan automatically. Select Scan in the shared dialog.
                chooseFolderScan(project, data.tag === "raw-folder" ? input.rawFolder : input.scanFolder);
            else
                project.loadDatasets(project.currentExperiment, input.scanFiles, true, true);
            MeasuredLoad.answerOneWay(test, replacementQuestion(), true);
        }, {uncheck: ["excludedRegions", "background", "scale"]});
        // Grouped files formerly enabled Sequential. Both explicit organizations load in Single.
        compare(project.analysis.fittingMode, "single", "Analysis starts in Single after the measurements load");
        if (joint) {
            // The experiment table shows one series row. The original suffix groups are its two banks.
            compare(project.experimentGroups.count, 1, "The grouped series occupies one experiment-table row");
            compare(project.bankLabels.length, 2, "Conversion to XYE keeps the two original suffix groups");
            compare(project.seriesPointCount, 2, "Each original group contributes only its two measured members");
        } else {
            verify(project.scan, "The explicit list or same-type folder forms one scan");
            compare(project.experiments.count, 2, "A GSAS folder reads its two measured files and ignores the binary RAW");
        }
        checkPattern(input.normalized[0]);
        SaveOutcome.verifySave(this, Session, () => Session.save(),
                               "Ordinary Save records the copied GSAS series");
        const location = Session.projectDirectoryUrl(project.path);
        const analysis = SettingsProof.text(location, "analysis/analysis.edi");
        const record = /^_sequential_fit\.data_dir\s+(.+)$/m.exec(analysis);
        const folder = joint ? "scans/series" : record?.[1].trim().replace(/^['"]|['"]$/g, "");
        verify(folder && folder.startsWith("scans/"), "The saved observations belong to the native project scan folder");
        const files = joint ? input.joint : data.tag === "raw-folder" ? input.rawFiles : input.scanFiles;
        for (let index = 0; index < files.length; ++index) {
            const original = files[index].split("/").pop();
            const leaf = joint ? original + ".xye" : original.replace(/\.[^.]+$/, ".xye");
            const copy = SettingsProof.fileObservation(location, folder + "/" + leaf);
            verify(copy.exists, "The native project owns the converted file " + leaf);
            const rows = copy.text.split(/\r?\n/).map(line => line.trim())
                .filter(line => /^[+\-]?\d/.test(line))
                .map(line => line.split(/\s+/).map(Number));
            compare(rows, joint ? input.jointRows[index] : input.normalized[0],
                    "Every copied XYE holds its own calculated GSAS x, Y and sigma");
        }
    }

    function test_refuses_separate_nexus_scan_members_data() {
        return [{tag: "linked", copy: false}, {tag: "copied", copy: true}, {tag: "joint", joint: true}];
    }

    function test_refuses_separate_nexus_scan_members(data) {
        const files = fixture().nexus;
        refuses(project => {
            if (data.joint)
                project.loadSeriesOfJointFits(project.currentExperiment, files, true);
            else
                project.loadDatasets(project.currentExperiment, files.slice(0, 2), true, data.copy);
        }, message => {
            verify(/(?:NeXus|HDF5)/i.test(message) && /separate experiments/i.test(message) &&
                   /\b(?:one|single)\b[^.\n]*\bseries\b/i.test(message),
                   "The scan refusal names the format and the usable alternatives. " + message);
        });
    }

    function test_preserves_plain_columns() {
        const input = fixture();
        const project = Session.project;
        for (const file of [input.plain, input.comment, input.title]) {
            project.loadDataInto(project.currentExperiment, file);
            MeasuredLoad.answerOneWay(test, replacementQuestion(), true);
            const dialog = findChild(app, "dataLoad.options");
            tryVerify(() => dialog && dialog.opened, 8000,
                      "The plain file is accepted and asks its ordinary measured-data questions");
            verify(project.applyDataLoadDefaults(), "The real load accepts the default measured-data options");
            const filename = file.split("/").pop();
            tryVerify(() => !project.loadingData && !project.calculating && Probe.datasetReady(project) &&
                      project.currentExperiment.dataFile === filename,
                      8000, "The accepted column file has replaced the earlier measurement");
            compare(pattern(), input.rows, "The plain intensities and uncertainties are identical for the plain, BANK-title and bank-comment forms");
        }
    }
}
