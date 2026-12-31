// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0

TestCase {
    name: "ScanRunRecord"
    when: windowShown

    function cleanup() {
        SettingsProof.releaseScanStop();
        Session.closeProject();
    }

    function openScan(expectedDatasets) {
        const path = Probe.referenceUrl("project");
        verify(Session.openProject(path), "The application opens the private extracting scan: " + Session.lastError);
        const project = Session.project;
        verify(project.scan, "The test exercises the application's sequential fit");
        tryVerify(() => !project.calculating && Probe.datasetReady(project), 10000,
                  "The scanned pattern is live before Fit starts");
        compare(project.datasets.count, expectedDatasets, "The fixture presents the expected file inventory");
        return project;
    }

    function startScan(expectedDatasets) {
        const project = openScan(expectedDatasets);
        const fit = project.fit;
        const began = Date.now();
        fit.start();
        tryVerify(() => !fit.running && fit.outcome !== "", 25000,
                  "The real scan worker publishes a terminal outcome");
        return {fit, elapsed: (Date.now() - began) / 1000};
    }

    function test_record_both_results() {
        const {fit} = startScan(2);
        compare(fit.scanFitted, 2, "The prior run fits both real datasets");
    }

    function test_start_fresh_after_the_fit() {
        const path = Probe.referenceUrl("project");
        verify(Session.openProject(path), "The application reopens the saved scan: " + Session.lastError);
        const project = Session.project;
        project.currentExperimentIndex = 1;
        const fit = project.fit;
        tryVerify(() => project.currentDatasetIndex === 1 && !project.calculating &&
                        Probe.datasetReady(project), 10000,
                  "The usable second pattern is selected before the fresh run");
        const question = createTemporaryObject(replacementQuestion, this, {target: project});
        verify(question && question.valid, "The fresh-fit replacement question is observable");
        verify(fit.replacesResults(), "The next fit starts afresh over the two earlier fitted rows");
        fit.start();
        tryCompare(question, "count", 1, 2000, "Fitting afresh asks before replacing earlier results");
        const [id, name] = question.signalArguments[0];
        compare(name, "statusBar.fit.againDialog", "The accepted question is for fitting every dataset again");
        verify(SettingsProof.armScanStop(project, "02.xy"),
               "The existing scan observer holds the real worker at the second dataset");
        project.answerOneWay(id, true);
        tryVerify(() => SettingsProof.scanStopReady(project), 10000,
                  "The usable second dataset starts before any new fit row is published");
        compare(SettingsProof.scanStopFacts(project).file, "02.xy",
                "The running worker has reached the second authored dataset");
        compare(fit.scanFitted, 0, "The fresh run has not yet published a fitted dataset");
        verify(SettingsProof.write(Probe.referenceUrl(""), "interrupt-ready", "second fit"),
               "The parent can terminate the live app after the second fit starts");
        tryVerify(() => false, 15000, "The parent terminates this process without running cleanup");
    }

    function test_reopen_interrupted_scan() {
        verify(Session.openProject(Probe.referenceUrl("project")),
               "The application opens the scan after abrupt termination: " + Session.lastError);
        const project = Session.project;
        tryVerify(() => !project.calculating, 10000,
                  "The reopened scan is ready to show its results");
        verify(SettingsProof.write(Probe.referenceUrl(""), "reopened.json",
                                   JSON.stringify({fitted: project.fit.scanFitted})),
               "The parent reads the number of earlier fits the reopened scan shows");
    }

    function repeatScan(project) {
        const fit = project.fit;
        const question = createTemporaryObject(replacementQuestion, this, {target: project});
        verify(question && question.valid, "The real repeated-fit confirmation is observable");
        compare(fit.scanFitted, 2, "Both earlier joint points are still fitted before repeating");
        verify(fit.replacesResults(), "Fit again is about the complete prior scan");
        fit.start();
        tryCompare(question, "count", 1, 2000, "Fit again asks before replacing completed results");
        const [id, name] = question.signalArguments[0];
        compare(name, "statusBar.fit.againDialog", "The confirmation is the real Fit again question");
        project.answerOneWay(id, true);
    }

    function killBoundary(afterFirstRow) {
        const project = openScan(2);
        const fit = project.fit;
        const fitted = createTemporaryObject(fitSignal, this, {target: fit, signalName: "scanFittedChanged"});
        verify(fitted && fitted.valid, "The application's fitted-row publication is observable");
        verify(SettingsProof.armScanStops(project, ["p1", "p2"]), "The genuine scan worker can hold both points");
        repeatScan(project);
        tryVerify(() => SettingsProof.scanStopReady(project), 10000, "The first repeated point waits before fitting");
        const first = SettingsProof.scanStopFacts(project);
        compare(first.file, "p1", "The first held point has the first authored identity");
        const starts = {[first.file]: first.starts};
        const before = fit.scanFitted;
        fitted.clear();
        if (afterFirstRow) {
            verify(SettingsProof.nextScanStopWithoutDelivery(project, "p2"),
                   "The worker reaches point two while the GUI stays on this stack");
            const second = SettingsProof.scanStopFacts(project);
            verify(second.ready, "The second native fit has its own captured start and is still held");
            starts[second.file] = second.starts;
        }
        compare(fitted.count, 0, "The GUI has accepted no fitted row since the first point was held");
        compare(fit.scanFitted, before, "The number shown by the app still belongs to the pre-delivery frame");
        verify(SettingsProof.write(Probe.referenceUrl(""), "interruption.json",
                                   JSON.stringify({pid: first.pid, starts, afterFirstRow, delivered: fitted.count})),
               "The parent receives the starting values and can check the stable disk boundary");
        SettingsProof.waitForScanCrash();
        fail("The parent must kill this process while the GUI and worker are still held");
    }

    function test_repeat_before_first_row() { killBoundary(false); }
    function test_repeat_after_first_row() { killBoundary(true); }

    function test_reset_recovered_scan() {
        const project = openScan(2);
        const fit = project.fit;
        verify(fit.canReset, "The reopened scan offers Reset fits for its surviving rows");
        const question = createTemporaryObject(replacementQuestion, this, {target: project});
        verify(question && question.valid, "The real Reset fits confirmation is observable");
        fit.reset();
        tryCompare(question, "count", 1, 2000, "Reset fits asks before removing the results");
        const [id, name] = question.signalArguments[0];
        compare(name, "statusBar.fit.resetDialog", "The accepted question is the real Reset fits action");
        project.answerOneWay(id, true);
        tryVerify(() => fit.scanFitted === 0 && !fit.canReset && !project.calculating, 10000,
                  "Reset fits leaves no fitted row or resettable results");
    }

    function test_full_volume_refuses_repeat() {
        const project = openScan(2);
        const fit = project.fit;
        const refused = createTemporaryObject(fitSignal, this, {target: fit, signalName: "refused"});
        const running = createTemporaryObject(fitSignal, this, {target: fit, signalName: "runningChanged"});
        verify(refused && refused.valid && running && running.valid, "Fit refusal and admission are observable");
        repeatScan(project);
        tryCompare(refused, "count", 1, 8000, "The user is told when the scan cannot copy its previous results");
        const [reason] = refused.signalArguments[0];
        verify(reason.includes("could not be copied") && reason.includes("No space left on device"),
               "The refusal says that the results copy ran out of space: " + reason);
        compare(running.count, 0, "No worker started after the result copy hit the volume limit");
        compare(fit.scanFitted, 2, "The same two complete earlier points are still displayed");
    }

    Component {
        id: fitSignal
        SignalSpy {}
    }

    Component {
        id: replacementQuestion
        SignalSpy { signalName: "oneWayAsked" }
    }

    function test_record_first_result() {
        const {fit} = startScan(1);
        compare(fit.scanFitted, 1, "The first run produced the row that owns the old record");
        verify(fit.outcome !== "failed", "The first extracting fit completes: " + fit.status);
    }

    function test_refused_append_takes_no_result() {
        const {fit} = startScan(2);
        compare(fit.scanFitted, 1, "The blocked row leaves exactly the previous dataset fitted");
        compare(fit.outcome, "failed", "The live fit status names the refused append as a failed attempt");
        compare(fit.status, "Failed", "The current fit status shows Failed to the user");
    }

    function test_writable_append_takes_the_new_result() {
        const {fit, elapsed} = startScan(2);
        compare(fit.scanFitted, 2, "Restoring write access lets the same second file complete");
        verify(fit.outcome !== "failed" && fit.outcome !== "stopped",
               "The writable Continue completes the extraction: " + fit.status);
        const folder = Probe.referenceUrl("");
        verify(SettingsProof.write(folder, "continue.json", JSON.stringify({elapsed})),
               "The test records its independent elapsed time around Continue");
    }
}
