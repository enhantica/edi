import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0

TestCase {
    id: test
    name: "PhaseScanState"
    when: windowShown
    visible: true
    width: 1000
    height: 800
    property var project: Session.project
    SignalSpy {
        id: running
        target: test.project ? test.project.fit : null
        signalName: "runningChanged"
    }
    SignalSpy {
        id: rereadRefused
        target: test.project
        signalName: "refused"
    }
    SignalSpy {
        id: told
        target: test.project
        signalName: "message"
    }
    EvolutionChart {
        id: chart
        width: 800
        height: 500
        project: test.project
    }
    // Made only for a scan with skipped files: it is slow to make.
    Loader {
        id: pattern
        active: false
        width: 800
        height: 500
        sourceComponent: PatternChart {
            settingsPage: "pattern"
            axisProject: test.project
            experiment: test.project ? test.project.currentExperiment : null
        }
    }
    Component {
        id: descriptionFactory
        DescriptionTab { width: 1000; height: 600; project: test.project }
    }
    Component {
        id: questionFactory
        SignalSpy { signalName: "oneWayAsked" }
    }
    property int largestFitted: 0
    Connections {
        target: test.project ? test.project.fit : null
        function onScanFittedChanged() {
            test.largestFitted = Math.max(test.largestFitted, test.project.fit.scanFitted);
        }
    }
    // Whether every count of a scan's file is zero.
    function holdsZerosOnly(name) {
        const file = Probe.referenceUrl("project/experiments/scan/" + name);
        const rows = Probe.readFile(decodeURIComponent(String(file)).slice(7)).trim().split("\n");
        return rows.every(row => Number(row.trim().split(/\s+/)[1]) === 0);
    }
    // A file with no point that a fit can use is named when it is the chosen one, and the chart keeps its pattern.
    function checkUnusable(index) {
        const name = "0" + (index + 1) + ".xy";
        compare(project.currentExperimentIndex, index, "The file without usable points is the chosen one");
        if (holdsZerosOnly(name)) {
            // Before: such a file was refused in the project's error and not shown. After: it is shown, and Messages names it.
            const line = name + ": every count is zero, so the points are shown and no fit uses them";
            tryVerify(() => told.signalArguments.some(given => String(given[0]).endsWith(line)), 3000, "Messages names the file whose every count is zero");
            tryVerify(() => !project.calculating && Probe.datasetReady(project), 3000, "A file of zero counts is shown");
            compare(project.lastError, "", "A shown file of zero counts is no error");
        } else {
            tryVerify(() => !project.calculating && project.lastError.includes(name + "' holds no point that a fit can use"), 3000, "The app names the file that holds no point a fit can use");
            verify(!Probe.datasetReady(project), "A dataset without usable points does not count as shown");
        }
        const curves = Probe.objectsNamed(pattern.item, "chart.series.calc");
        compare(curves.length, 1, "The pattern chart is still shown");
        tryVerify(() => curves[0].count > 0, 3000, "The pattern chart keeps its calculated curve");
    }
    // Every skipped file is chosen once, then a file with points, as a user would to go on.
    function checkReopened(skipped, usable) {
        if (!skipped.includes(project.currentExperimentIndex))
            tryVerify(() => !project.calculating && Probe.datasetReady(project), 3000, "The reopened dataset finishes projecting before checking Fit");
        for (const index of skipped) {
            project.currentExperimentIndex = index;
            checkUnusable(index);
        }
        if (usable.length) {
            project.currentExperimentIndex = usable[0];
            tryVerify(() => !project.calculating && Probe.datasetReady(project), 3000, "A file with points is shown after one without");
            compare(project.currentExperimentIndex, usable[0], "The chosen file with points stays chosen");
            compare(project.lastError, "", "A shown file leaves no message behind");
        }
    }
    function test_observe() {
        const expected = JSON.parse(Probe.readFile(decodeURIComponent(String(Probe.referenceUrl("expected.json")).slice(7))));
        pattern.active = expected.kind === "retained-scan" || (expected.skipped !== undefined && expected.skipped.length > 0);
        const openedAt = Date.now();
        Session.openProject(Probe.referenceUrl("project"));
        if (expected.refusal_budget_ms !== undefined)
            verify(Date.now() - openedAt < expected.refusal_budget_ms, "Unsupported notes are refused within the I/O bound after app startup");
        if (expected.kind === "authors") {
            compare(project.authors, expected.authors, "The app exposes the displayed authors with empty CIF markers removed");
            const description = createTemporaryObject(descriptionFactory, test);
            verify(description !== null, "The actual Description tab must instantiate");
            verify(waitForRendering(description), "The Description tab must render before observing authors");
            const field = Probe.visibleControl(description, "project.authors");
            verify(field !== null, "The visible Description tab owns the Authors field");
            compare(field.text, expected.authors, "The Authors field displays names and leaves CIF nulls blank");
            Session.closeProject();
            return;
        }
        if (expected.kind === "state-open") {
            if (expected.valid) {
                verify(Session.hasProject, "Absent and regular symlink state opens through the actual app");
                compare(Probe.scanIndexError(project), "", "Supported state kinds produce a valid complete app index");
            } else {
                const diagnostic = Session.hasProject ? project.fit.unavailableReason : Session.lastError;
                verify(diagnostic.includes(expected.filename), "App open identifies an unsupported results or provenance path");
                if (Session.hasProject)
                    verify(!project.fit.available, "Unsupported retained state prevents a misleading app run");
            }
            return;
        }
        if (expected.kind === "reread") {
            verify(Session.hasProject, "The post-index witness first opens regular complete results");
            tryVerify(() => !project.calculating && Probe.datasetReady(project), 3000, "Initial regular dataset projection finishes before path replacement");
            compare(project.fit.scanFitted, 3, "The actual app accepts three complete rows before the path changes");
            compare(Probe.scanIndexError(project), "", "The reread witness starts with a valid index");
            if (expected.reader === "evolution") {
                compare(project.lastError, "", "The Evolution witness begins without an earlier project error");
                tryCompare(project.evolution, "count", 3, 3000, "Regular complete results initially draw all three Evolution points");
                rereadRefused.clear();
            }
            verify(Probe.replaceState(Probe.referenceUrl("project/analysis/results.csv"), Probe.referenceUrl("replacement")), "The authored replacement changes the results path after successful indexing");
            const diagnostic = Probe.scanReread(project, expected.reader);
            if (expected.reader === "evolution") {
                if (!expected.valid)
                    tryCompare(rereadRefused, "count", 1, 3000, "The asynchronous Evolution reread reports exactly one project refusal");
                tryCompare(project.evolution, "count", expected.valid ? 3 : 0, 3000, "Evolution rereads retain valid points and clear every point after a refusal");
                if (expected.valid) {
                    compare(rereadRefused.count, 0, "A regular symlink reread completes without an Evolution refusal");
                    compare(project.lastError, "", "A readable Evolution series leaves the project error clear");
                } else {
                    const refusal = rereadRefused.signalArguments[0][0];
                    verify(refusal.includes("results.csv"), "The Evolution refusal names the unsupported results path");
                    compare(project.lastError, refusal, "The project refusal signal and lastError carry the same reread diagnostic");
                }
            } else if (expected.valid) {
                compare(diagnostic, "", "A regular symlink remains readable through both post-index readers");
            } else {
                verify(diagnostic.includes("results.csv"), "The post-index reader refuses an unsupported results path before opening it");
            }
            return;
        }
        if (expected.kind === "retained-scan" || expected.kind === "single-after-skips") {
            verify(Session.hasProject, "The actual app opens retained rowless completed scan history");
            if (expected.kind === "retained-scan")
                checkUnusable(0);
            else
                tryVerify(() => !project.calculating && Probe.datasetReady(project), 3000, "The initial retained dataset view finishes before persistence actions");
            compare(project.fit.scanFitted, 0, "The retained all-skipped scan has no fitted result rows");
            compare(project.fit.scanProgress, 1, "All-skipped retained history still accounts for the entire population");
            const wasScan = project.fit.scanSummary;
            if (expected.kind === "single-after-skips") {
                project.currentExperimentIndex = 0;
                tryVerify(() => project.currentExperimentIndex === 0 && project.readyForEdit(), 3000,
                          "The selected dataset finishes loading before the Single mode edit");
                project.analysis.fittingMode = "single";
                compare(project.analysis.fittingMode, "single", "The project accepts the Single mode");
                tryVerify(() => !project.calculating && Probe.datasetReady(project) && project.fit.available, 3000, "A positive selected dataset permits an actual single fit after rowless scan history");
                project.fit.start();
                tryVerify(() => running.count >= 2 && !project.fit.running, 3000, "The actual single-fit worker finishes after the all-skipped scan");
                verify(project.fit.canUndo, "The single fit produced a real accepted record rather than a refusal");
            }
            const lastSingle = Probe.scanLastSingle(project);
            const outcome = project.fit.outcome;
            verify(Session.saveAs(Probe.referenceUrl("saved")), "The actual app saves the newest run over all-skipped history");
            Session.closeProject();
            told.clear();
            verify(Session.openProject(Probe.referenceUrl("saved")), "The saved all-skipped history reopens through actual indexing");
            if (expected.kind === "single-after-skips") {
                verify(lastSingle && Probe.scanLastSingle(project), "A single fit after an all-skipped scan persists last_single and reopens as the latest run");
                verify(!project.fit.scanSummary, "Reopen selects the last single fit rather than an older rowless scan summary");
                compare(project.fit.outcome, outcome, "The reopened single fit retains its actual terminal record");
            } else {
                verify(wasScan && project.fit.scanSummary, "All-skipped scan summary survives actual app save and reopen");
                compare(project.fit.scanFitted, 0, "Reopened all-skipped summary retains its rowless fitted count");
                compare(project.fit.scanProgress, 1, "Reopened all-skipped summary retains complete processed progress");
                compare(project.fit.outcome, outcome, "All-skipped round trip retains its real scan outcome");
                checkReopened([0, 1, 2], []);
            }
            return;
        }
        if (expected.kind === "notes") {
            const diagnostic = Session.hasProject ? project.fit.unavailableReason : Session.lastError;
            verify(diagnostic.includes("scan-notes.csv"), "Malformed persisted notes require one explicit core/app diagnostic");
            compare(diagnostic.split("\n").filter(s => s.trim()).length, 1, "Malformed notes produce one diagnostic instead of a partial recovered state");
            if (Session.hasProject)
                verify(!project.fit.available, "Unrecoverable notes must prevent a misleading scan start");
            return;
        }
        verify(Session.hasProject, "The authored multiphase scan opens through the actual app session");
        tryVerify(() => !project.calculating, 3000, "Initial app calculation finishes before the scan starts");
        verify(project.fit.available, "A fresh or partially completed scan permits a run");
        compare(project.fit.continuable, expected.resume, "A partially processed scan offers Continue");
        project.fit.start();
        tryVerify(() => running.count >= 2 && !project.fit.running, 3000, "The real app worker enters and completes the entire scan");
        verify(project.fit.available, "A completed scan offers Fit again, including when every file was skipped");
        verify(!project.fit.continuable, "A scan with every file processed offers no Continue");
        verify(project.fit.canReset, "A completed scan, including an all-skipped scan, permits Reset");
        compare(project.fit.scanProgress, 1, "All processed files contribute to completed progress");
        compare(project.fit.scanFitted, expected.values.length, "The fitted count excludes rowless skipped files");
        verify(largestFitted <= expected.values.length, "Live fitted counts must never include skipped files");
        verify(project.fit.scanSummary, "An all-skipped completion still has a completed scan summary");
        if (expected.values.length) {
            const names = Probe.rows(project.evolution.parameters).map(row => row.name);
            const phaseScales = ["pattern.linked_structure.alpha.scale", "pattern.linked_structure.beta.scale"];
            const shownScales = names.filter(name => /^pattern\.linked_structure\.[^.]+\.scale$/.test(name)).sort();
            compare(shownScales, phaseScales, "Evolution lists each of the two authored free phase scales exactly once");
            phaseScales.forEach((name, component) => {
                project.evolution.currentParameter = names.indexOf(name);
                project.evolution.xMode = 1;
                tryVerify(() => expected.values.every((row, index) =>
                    project.evolution.datasetAt(expected.places[index] + 1, row[component], .001, .000002) === expected.places[index]),
                    3000, "The asynchronously loaded curve recovers every authored phase coefficient");
                compare(project.evolution.count, expected.values.length, "Evolution retains every successful result point");
                const layer = Probe.visibleControl(chart, "evolution.points");
                verify(layer !== null, "The visible Evolution chart owns the measured point layer");
                tryCompare(layer, "count", expected.values.length, 3000, "The visible layer receives every per-phase result point");
            });
        }
        verify(Session.saveAs(Probe.referenceUrl("saved")), "The app saves completed multiphase results");
        Session.closeProject();
        told.clear();
        verify(Session.openProject(Probe.referenceUrl("saved")), "Saved multiphase scan results reopen in the app");
        checkReopened(expected.skipped, expected.places);
        verify(project.fit.available && !project.fit.continuable && project.fit.canReset, "Reopened completed scans allow Fit again and Reset without offering Continue");
        const question = createTemporaryObject(questionFactory, test, {target: project});
        project.fit.reset();
        compare(question.count, 1, "Reset asks before it removes the results, for it has no Undo");
        compare(question.signalArguments[0][1], "statusBar.fit.resetDialog", "The question is the one about Reset");
        verify(project.fit.canReset, "Nothing is removed before the answer");
        project.answerOneWay(question.signalArguments[0][0], true);
        verify(project.fit.available && !project.fit.continuable && !project.fit.canReset, "Reset clears fitted and rowless skipped completion state together");
        compare(project.fit.scanProgress, 0, "Reset returns processed progress to zero");
        Session.closeProject();
    }
}
