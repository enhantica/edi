// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtCore
import QtQuick
import QtQuick.Controls
import QtTest

import edi.app
import edi.app.test

// Save data as CSV and Save structure as CIF: a scan's button opens a menu naming the shown dataset's file and the number
// of files, every dataset's is written with its progress, and a fit that would write many files asks first.
Item {
    id: root

    width: 1100
    height: 700

    property url scan
    readonly property string out: StandardPaths.writableLocation(StandardPaths.TempLocation)

    SaveDataButton {
        id: save
        x: 10
        y: 600
        project: Session.project
        pattern: true
        structure: true
    }
    StatusBar {
        id: bar
        width: root.width
    }
    SignalSpy {
        id: savedSpy
        target: Session.project ? Session.project.patternExport : null
        signalName: "saved"
    }
    SignalSpy {
        id: failedSpy
        target: Session.project ? Session.project.patternExport : null
        signalName: "failed"
    }

    TestCase {
        id: test

        name: "PatternExport"
        when: windowShown

        function init() {
            root.scan = TestFiles.url(TestFiles.copyFolder(ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20_scan-3f/project")));
            verify(Session.openProject(root.scan), Session.lastError);
            tryVerify(() => Session.project.currentExperiment !== null, 10000);
            wait(1000);
            savedSpy.clear();
            failedSpy.clear();
        }
        function cleanup() {
            Session.closeProject();
        }

        function test_a_the_scan_menu() {
            const button = findChild(save, "mainArea.saveData");
            mouseClick(button);
            const menu = findChild(button, "mainArea.saveData.menu");
            tryCompare(menu, "opened", true);
            verify(button.checked);
            verify(menu.y + menu.height <= 0);
            compare(menu.itemAt(1).hint, Session.project.patternExport.shownName());
            verify(menu.itemAt(1).hint.endsWith(".csv"));
            compare(menu.itemAt(2).hint, "3 files");
            mouseClick(button);
        }
        function test_b_the_shown_dataset() {
            Session.project.patternExport.saveShown(root.out + "/shown.csv");
            compare(failedSpy.count, 0);
            compare(savedSpy.count, 1);
        }
        function test_c_every_dataset() {
            const patterns = Session.project.patternExport;
            verify(!patterns.allLarge());
            // A folder of its own: one a run before left files in keeps them, as the user was not asked.
            patterns.saveAll(root.out + "/all-" + Date.now());
            verify(patterns.saving);
            compare(patterns.total, 3);
            tryCompare(savedSpy, "count", 1, 60000);
            compare(failedSpy.count, 0);
            compare(patterns.done, 3);
            verify(!patterns.saving);
            verify(savedSpy.signalArguments[0][0].indexOf("3 files") >= 0);
        }
        function test_d_the_structure() {
            const patterns = Session.project.patternExport;
            verify(patterns.structureName().endsWith(".cif"));
            patterns.saveStructure(root.out + "/structure.cif");
            compare(failedSpy.count, 0);
            compare(savedSpy.count, 1);
        }
        function test_e_many_files_are_asked_about_data() {
            return [
                {tag: "continue", button: Dialog.Yes, starts: true, writes: true},
                {tag: "without", button: Dialog.No, starts: true, writes: false},
                {tag: "cancel", button: Dialog.Cancel, starts: false, writes: false}
            ];
        }
        function test_e_many_files_are_asked_about(row) {
            const fit = Session.project.fit;
            Session.project.analysis.fittingMode = "sequential";
            Session.project.analysis.sequentialFit.savePatterns = true;
            tryCompare(fit, "available", true, 10000);
            fit.patternOutputAsked(600, "about 180 MB");
            const popup = findChild(bar, "statusBar.fit.patternsDialog");
            tryCompare(popup, "opened", true);
            compare(popup.standardButton(Dialog.Yes).text, "Continue");
            compare(popup.standardButton(Dialog.No).text, "Fit without saving");
            mouseClick(popup.standardButton(row.button));
            tryCompare(popup, "opened", false);
            if (!row.starts) {
                wait(500);
                verify(!fit.running);
                return;
            }
            tryCompare(fit, "running", true, 10000);
            tryCompare(fit, "running", false, 120000);
            const line = findRow(fit.results, "Patterns saved in analysis/patterns");
            compare(line, row.writes ? "3" : "");
        }
        function findRow(model, metric) {
            for (let i = 0; i < model.count; ++i)
                if (model.text(i, "metric") === metric)
                    return model.text(i, "value");
            return "";
        }
    }
}
