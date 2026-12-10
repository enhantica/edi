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

    function test_refuses_gsas(data) {
        const project = Session.project;
        const before = pattern();
        const originalCount = project.experiments.count;
        const originalUndo = project.canUndo;
        const error = findChild(app, "refusal.dialog");
        const options = findChild(app, "dataLoad.options");
        if (data.multiple)
            project.loadDatasets(project.currentExperiment, [data.plain, data.file], false, true);
        else
            project.loadDataInto(project.currentExperiment, data.file);
        tryVerify(() => (error && error.opened) || (options && options.opened) ||
                       project.experiments.count !== originalCount,
                  8000, "The measured-data workflow returns a visible result for the GSAS file");
        if (options && options.opened) {
            project.applyDataLoadDefaults();
            tryVerify(() => error && error.opened, 8000,
                      "Confirming the measured-data question refuses the GSAS input");
        }
        verify(error && error.opened, "The unsupported GSAS file opens the real refusal dialog");
        checkMessage(error.message);
        compare(project.experiments.count, originalCount, "Refusing mixed input publishes no partial experiments");
        compare(pattern(), before, "Refusing GSAS preserves the original measurements");
        compare(project.canUndo, originalUndo, "The refused measured-data request creates no Undo entry");
    }

    function test_preserves_plain_columns() {
        const input = fixture();
        const project = Session.project;
        for (const file of [input.plain, input.comment]) {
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
            compare(pattern(), input.rows, "The plain intensities and uncertainties are identical with or without the bank comment");
        }
    }
}
