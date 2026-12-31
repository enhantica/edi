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

    function startScan(expectedDatasets) {
        const path = Probe.referenceUrl("project");
        verify(Session.openProject(path), "The application opens the private extracting scan: " + Session.lastError);
        const project = Session.project;
        verify(project.scan, "The test exercises the application's sequential fit");
        tryVerify(() => !project.calculating && Probe.datasetReady(project), 10000,
                  "The scanned pattern is live before Fit starts");
        compare(project.datasets.count, expectedDatasets, "The fixture presents the expected file inventory");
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
