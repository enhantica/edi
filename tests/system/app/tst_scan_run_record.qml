// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0

TestCase {
    name: "ScanRunRecord"
    when: windowShown

    function cleanup() {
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
        fit.start();
        tryVerify(() => !fit.running && fit.outcome !== "", 25000,
                  "The real scan worker publishes a terminal outcome");
        return fit;
    }

    function test_record_first_result() {
        const fit = startScan(1);
        compare(fit.scanFitted, 1, "The first run produced the row that owns the old record");
        verify(fit.outcome !== "failed", "The first extracting fit completes: " + fit.status);
    }

    function test_refused_append_takes_no_result() {
        const fit = startScan(2);
        compare(fit.scanFitted, 1, "The blocked row leaves exactly the previous dataset fitted");
    }

    function test_writable_append_takes_the_new_result() {
        const fit = startScan(2);
        compare(fit.scanFitted, 2, "Restoring write access lets the same second file complete");
        verify(fit.outcome !== "failed", "The writable control completes the extraction: " + fit.status);
    }
}
