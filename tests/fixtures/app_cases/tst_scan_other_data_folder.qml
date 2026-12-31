// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app
import edi.app.test

// A fitted scan is pointed at another data folder: it is not fitted, the rows of the old folder's files are never shown
// for the new ones, and a new fit replaces them (ADR-0069). Undo brings the old folder and its results back.
Item {
    id: root

    width: 600
    height: 300

    SignalSpy {
        id: refusals
        target: Session.project ? Session.project.fit : null
        signalName: "refused"
    }

    TestCase {
        name: "ScanOtherDataFolder"
        when: windowShown

        readonly property string examples: "../../../" + ExampleRoots.fixed("pd-neut-cwl_cosio-d20_")

        function copyOf(part) {
            const folder = TestFiles.copyFolder(String(Qt.resolvedUrl(examples + part)).replace("file://", ""));
            verify(folder !== "");
            return folder;
        }
        function settled() {
            tryVerify(() => !Session.project.calculating && !Session.project.fit.running, 200000);
            tryVerify(() => Session.project.readyForEdit(), 30000);
        }
        function open(folder) {
            verify(Session.openProject(TestFiles.url(folder)), Session.lastError);
            settled();
        }
        function fit() {
            tryVerify(() => Session.project.fit.available, 30000);
            Session.project.fit.start();
            tryVerify(() => Session.project.fit.running, 5000);
            settled();
            compare(Session.project.fit.outcome, "success");
            compare(Session.project.fit.scanFitted, 3);
            verify(Session.project.evolution.fitted);
        }
        function save() {
            tryVerify(() => Session.save(), 30000);
            settled();
        }
        function results(folder) {
            return TestFiles.readText(folder + "/analysis/results.csv").trim().split("\n");
        }
        function notFitted(files) {
            const project = Session.project;
            compare(project.fit.scanRefused, false);
            compare(project.fit.outcome, "");
            compare(project.fit.status, "");
            compare(project.fit.scanFitted, 0);
            compare(project.fit.scanOk, 0);
            verify(!project.evolution.fitted);
            compare(project.evolution.count, 0);
            compare(project.datasets.count, files);
            tryVerify(() => project.fit.available, 30000);
            compare(refusals.count, 0);
        }
        function cleanup() {
            Session.closeProject();
        }

        function test_the_end_of_the_last_run_is_the_old_folders_data() {
            return [{tag: "stopped"}, {tag: "failed"}];
        }
        function test_the_end_of_the_last_run_is_the_old_folders(row) {
            const folder = copyOf("scan-3f/project");
            open(folder);
            fit();
            save();
            Session.closeProject();
            const file = folder + "/analysis/scan-run.json";
            const run = JSON.parse(TestFiles.readText(file));
            run.outcome = row.tag;
            verify(TestFiles.writeText(file, JSON.stringify(run)));
            open(folder);
            compare(Session.project.fit.outcome, row.tag);
            refusals.clear();

            verify(Session.project.locateDataFolder(TestFiles.url(copyOf("scan-3f/project/experiments/d20_scan"))),
                   Session.project.lastError);
            settled();
            notFitted(3);
            compare(Session.project.fit.elapsed, "");
            Session.project.undo();
            settled();
            compare(Session.project.fit.scanFitted, 3);
            Session.project.redo();
            settled();
            save();
            Session.closeProject();
            open(folder);
            notFitted(3);
            compare(Session.project.fit.elapsed, "");
        }

        function test_another_folder_is_not_fitted_data() {
            return [
                {
                    tag: "same names",
                    other: "scan-3f/project/experiments/d20_scan",
                    files: 3
                },
                {
                    tag: "other names",
                    other: "scan-162f/project/experiments/d20_scan",
                    files: 162
                }
            ];
        }
        function test_another_folder_is_not_fitted(row) {
            const folder = copyOf("scan-3f/project");
            open(folder);
            fit();
            save();
            const old = results(folder);
            compare(old.length, 4);
            refusals.clear();

            verify(Session.project.locateDataFolder(TestFiles.url(copyOf(row.other))), Session.project.lastError);
            settled();
            notFitted(row.files);
            compare(results(folder), old, "the old rows stay until the next fit");

            Session.project.undo();
            settled();
            verify(Session.project.evolution.fitted, "Undo brings the old folder's results back");
            compare(Session.project.fit.scanFitted, 3);
            Session.project.redo();
            settled();
            notFitted(row.files);

            save();
            notFitted(row.files);
            Session.closeProject();
            open(folder);
            notFitted(row.files);

            if (row.files !== 3)
                return;
            fit();
            save();
            const now = results(folder);
            compare(now.length, 4);
            for (const line of now.slice(1))
                verify(old.every(before => before.split(",")[0] !== line.split(",")[0]), line);
        }
    }
}
