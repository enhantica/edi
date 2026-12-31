// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app
import edi.app.test

TestCase {
    id: test
    name: "FitInputIdentity"
    when: windowShown

    required property var scenario
    readonly property var project: Session.project
    property var desktop

    function settled() {
        tryVerify(() => !project.calculating && !project.fit.running, 10000, "An opened, fitted or edited project must settle before its result is inspected");
    }

    function openProject() {
        verify(Session.openProject(TestFiles.url(scenario.root)), Session.lastError);
        AppState.open(AppState.Page.Analysis);
        settled();
    }

    function reopen() {
        Session.closeProject();
        openProject();
    }

    function status(outdated) {
        settled();
        tryVerify(() => project.fit.results.rowCount() > 0, 5000, "The accepted result must remain available to the user");
        const outcome = findChild(desktop.contentItem, "statusBar.fit.outcome");
        verify(outcome !== null, "Analysis must show the fit status");
        tryCompare(outcome, "valueText", outdated ? "Outdated" : "Success", 5000, "The visible status must distinguish edited inputs from the accepted result");
    }

    function save() {
        tryVerify(() => Session.save(), 10000, "The app's ordinary Save must succeed");
        settled();
    }

    function fit() {
        project.fit.start();
        tryVerify(() => project.fit.results.rowCount() > 0 && !project.fit.running, 15000, "The first fit must publish its result before Save");
        save();
        status(false);
    }

    function selectBank() {
        project.currentExperimentIndex = scenario.index;
        tryCompare(project, "currentExperimentIndex", scenario.index, 5000, "The requested experiment must become the current one");
        compare(project.currentExperiment.name, scenario.bank, "The edit must reach its intended bank");
    }

    function capture(folder) {
        for (const name of ["analysis.edi", "results.csv", "results_experiments.csv"]) {
            const original = TestFiles.readText(scenario.root + "/analysis/" + name);
            verify(original.length > 0, "The first fit must publish " + name);
            verify(TestFiles.writeText(folder + "/analysis/" + name, original), "The test must capture only the first fit's own files");
        }
    }

    function modify() {
        const bank = project.currentExperiment;
        if (scenario.edit === "weight") {
            bank.datasetWeight = 3.25;
        } else if (scenario.edit === "points" && scenario.mode === "crystal") {
            compare(bank.toggleExcludedReflection(...scenario.initial), "", "The first reflection must be put back");
            compare(bank.toggleExcludedReflection(...scenario.changed), "", "A different reflection must be excluded");
        } else if (scenario.edit === "points") {
            const regions = bank.excludedRegions;
            const row = regions.rowCount() - 1;
            verify(row >= 0, "The first fit must start with an exclusion");
            regions.setEnd(row, scenario.changed[1]);
            regions.setStart(row, scenario.changed[0]);
        } else if (scenario.edit === "scale") {
            verify(bank.scale !== null, "The selected experiment must have a fitted scale");
            const changed = 1.7 * bank.scale.value;
            bank.scale.value = changed;
            compare(bank.scale.value, changed, "The fitted scale edit must be applied");
        } else {
            project.title = "Renamed specimen display";
            project.analysis.maxIterations = 17;
            project.analysis.chiSquareTolerance = 0.0004;
            project.currentStructure.bondDistanceIncrement = 0.37;
            verify(bank.scale !== null && bank.scale.free, "The first fit must vary its scale");
            verify(project.setParametersFree([bank.scale], false), "The Free change must be accepted");
            compare(bank.scale.free, false, "The edited scale must be fixed without changing value");
        }
    }

    function initTestCase() {
        const main = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(main.status === Component.Ready, main.errorString());
        desktop = main.createObject(null, {
            width: 1280,
            height: 900,
            visible: true
        });
        verify(desktop !== null, "The desktop window must start");
    }

    function cleanupTestCase() {
        Session.closeProject();
        desktop.destroy();
    }

    function test_preserves_result() {
        openProject();
        if (scenario.action === "fit") {
            fit();
            return;
        }
        if (scenario.action === "open") {
            status(scenario.outdated);
            return;
        }
        if (scenario.action === "legacy" || scenario.action === "save") {
            save();
            if (scenario.action === "save")
                reopen();
            status(scenario.action === "save" && scenario.outdated);
            return;
        }
        fit();
        capture(scenario.before);
        selectBank();
        modify();
        status(scenario.edit !== "settings");
        save();
        status(scenario.edit !== "settings");
        reopen();
        status(scenario.edit !== "settings");
        save();
        capture(scenario.after);
        if (scenario.edit === "weight") {
            selectBank();
            project.currentExperiment.datasetWeight = 1.75;
            status(false);
            save();
            reopen();
            status(false);
        }
    }
}
