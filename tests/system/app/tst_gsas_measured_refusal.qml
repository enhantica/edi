// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0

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
        const template = Probe.repoUrl("docs/user/cli/pd-neut-tof_cecoal-polaris/project");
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
                    .map(row => [row.x, row.intensityMeas, row.intensityMeasSu]);
    }

    function test_refuses_gsas_data() {
        const input = fixture();
        return Object.keys(input.banks).flatMap(name => [false, true].map(multiple => ({
            tag: name + (multiple ? "-multiple" : "-single"),
            file: input.banks[name],
            leaf: name,
            plain: input.plain,
            multiple
        })));
    }

    function checkMessage(message) {
        verify(/\bGSAS\b/i.test(message), "The refusal explains that the file is GSAS. " + message);
        verify(/\b(export|convert)\b/i.test(message) && /\bbanks?\b/i.test(message) &&
               /\b(x\W+y|three columns|3 columns)\b/i.test(message) &&
               /\b(s\.?\s*u\.?|sigma|uncertaint\w*)\b/i.test(message) &&
               /(?:\bper\s+|\/\s*)(?:microseconds?|[µμu]s)\b/i.test(message),
               "The refusal tells the user to export x, y and uncertainty per bank with intensity per microsecond. " + message);
    }

    function refuses(start, checkReason) {
        const project = Session.project;
        const before = [pattern(), project.currentExperiment.text.inputText, project.experiments.count,
                        project.scan, project.canUndo, project.modified];
        const error = findChild(app, "refusal.dialog");
        const options = findChild(app, "dataLoad.options");
        start(project);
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

    function namedGsas(message, leaf) {
        checkMessage(message);
        verify(message.includes(leaf), "The refusal names the unsupported input " + leaf + ": " + message);
    }

    function test_refuses_gsas(data) {
        refuses(project => {
            if (data.multiple)
                project.loadDatasets(project.currentExperiment, [data.plain, data.file], false, true);
            else
                project.loadDataInto(project.currentExperiment, data.file);
        }, message => namedGsas(message, data.leaf));
    }

    function test_refuses_non_template_members_data() {
        return ["folder-linked", "folder-copied", "joint-later", "crystal-dat", "crystal-h5"]
                   .map(tag => ({tag}));
    }

    function test_refuses_non_template_members(data) {
        const input = fixture();
        const project = Session.project;
        const crystal = data.tag.startsWith("crystal");
        const folder = data.tag.startsWith("folder");
        const file = crystal ? input.crystal[data.tag === "crystal-h5" ? 1 : 0] :
                     folder ? input.folder + "/02-gsas.dat" : input.joint[3];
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
            else if (folder)
                target.loadDatasetFolder(target.currentExperiment, input.folder, data.tag === "folder-copied");
            else
                target.loadSeriesOfJointFits(target.currentExperiment, input.joint, true);
        }, message => namedGsas(message, file.split("/").pop()));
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
            verify(project.loadDataInto(project.currentExperiment, file),
                   "An ordinary column file enters the measured-data workflow");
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
