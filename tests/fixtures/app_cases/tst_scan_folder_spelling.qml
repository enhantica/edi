// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app
import edi.app.test

// The project and the rows of its results may name one data folder in different ways: absolute, relative to the project,
// or through a link (ADR-0069). The scan is then fitted, and Save all patterns writes the fitted curves of each dataset,
// never those of the template. So does a read-only project, which opens as a copy in another place.
Item {
    id: root

    width: 600
    height: 300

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
        name: "ScanFolderSpelling"
        when: windowShown

        readonly property string examples: "../../../docs/user/cli/pd-neut-cwl_cosio-d20_scan-3f/project"
        readonly property string inside: "experiments/d20_scan"
        readonly property var rowFiles: ["results.csv", "results-provenance.csv", "scan-notes.csv"]
        property int exports: 0
        property string locked: ""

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
        }
        function save() {
            tryVerify(() => Session.save(), 30000);
            settled();
        }
        function replaced(file, from, to) {
            const text = TestFiles.readText(file);
            verify(text.indexOf(from) >= 0, file);
            verify(TestFiles.writeText(file, text.split(from).join(to)));
        }
        function nameFolder(folder, place) {
            replaced(folder + "/analysis/analysis.edi", "_sequential_fit.data_dir " + inside,
                     "_sequential_fit.data_dir " + place);
        }
        function nameRows(folder, place) {
            for (const name of rowFiles)
                if (TestFiles.readText(folder + "/analysis/" + name).indexOf(inside + "/") >= 0)
                    replaced(folder + "/analysis/" + name, inside + "/", place + "/");
            verify(TestFiles.readText(folder + "/analysis/results.csv").indexOf(place + "/") >= 0);
        }
        // The files Save all patterns writes, one text per dataset.
        function patterns() {
            const out = copyOf("/structures") + "/patterns-" + (++exports);
            savedSpy.clear();
            failedSpy.clear();
            Session.project.patternExport.saveAll(TestFiles.url(out));
            tryVerify(() => savedSpy.count + failedSpy.count > 0, 60000);
            compare(failedSpy.count, 0, failedSpy.count ? failedSpy.signalArguments[0][0] : "");
            const texts = [];
            for (const name of ["all594687", "all594791", "all594842"]) {
                // The export makes a folder of its own in the chosen one.
                const text = TestFiles.readText(savedFolder() + "/" + name + ".csv");
                verify(text !== "", savedFolder() + "/" + name + ".csv");
                texts.push(text);
            }
            return texts;
        }
        function savedFolder() {
            const text = savedSpy.signalArguments[0][0];
            return text.substring(text.indexOf("/"));
        }
        function areFitted(texts, fitted, template) {
            compare(Session.project.fit.scanFitted, 3);
            verify(Session.project.evolution.fitted);
            for (let at = 0; at < 3; ++at) {
                verify(fitted[at] !== template[at], "the fit changed the curve");
                verify(texts[at] !== template[at], "the template's curve was written");
                verify(texts[at] === fitted[at], "not the fitted curve");
            }
        }
        function cleanup() {
            if (locked !== "")
                TestFiles.setWritable(locked, true);
            locked = "";
            Session.closeProject();
        }

        function test_the_fitted_curves_are_saved_data() {
            return [
                {tag: "absolute rows", rows: "absolute"},
                {tag: "absolute folder", folder: "absolute"},
                {tag: "rows through a link", rows: "link"},
                {tag: "folder through a link", folder: "link"}
            ];
        }
        function test_the_fitted_curves_are_saved(row) {
            const folder = copyOf("");
            open(folder);
            const template = patterns();
            fit();
            save();
            const fitted = patterns();
            Session.closeProject();

            const data = folder + "/" + inside;
            const place = kind => kind === "link" ? TestFiles.linkTo(data) : data;
            if (row.rows)
                nameRows(folder, place(row.rows));
            if (row.folder)
                nameFolder(folder, place(row.folder));
            open(folder);
            areFitted(patterns(), fitted, template);
        }

        function test_an_absolute_folder_before_the_save() {
            const folder = copyOf("");
            nameFolder(folder, folder + "/" + inside);
            open(folder);
            const template = patterns();
            fit();
            const before = patterns();
            save();
            areFitted(before, patterns(), template);
        }

        function test_a_folder_that_cannot_be_followed_is_refused() {
            const folder = copyOf("");
            open(folder);
            fit();
            save();
            Session.closeProject();
            nameRows(folder, TestFiles.linkTo(""));
            open(folder);
            compare(Session.project.fit.scanFitted, 0);
            savedSpy.clear();
            failedSpy.clear();
            Session.project.patternExport.saveAll(TestFiles.url(copyOf("/structures")));
            tryVerify(() => savedSpy.count + failedSpy.count > 0, 60000);
            compare(savedSpy.count, 0);
            verify(failedSpy.signalArguments[0][0].indexOf("cannot be followed") >= 0, failedSpy.signalArguments[0][0]);
        }

        // Both folders lie in scratch folders of one parent.
        function linkedOutside(folder) {
            nameFolder(folder, "../../" + copyOf("/" + inside).split("/").slice(-2).join("/"));
        }

        function test_a_save_that_copies_the_data_keeps_the_results() {
            const folder = copyOf("");
            linkedOutside(folder);
            open(folder);
            const template = patterns();
            fit();
            const fitted = patterns();
            Session.project.includeDataOnSave = "all";
            save();
            verify(TestFiles.readText(folder + "/analysis/results.csv").indexOf("\nscans/d20/") >= 0);
            areFitted(patterns(), fitted, template);
            Session.closeProject();
            open(folder);
            compare(Session.project.fit.outcome, "success");
            areFitted(patterns(), fitted, template);
        }

        function test_a_read_only_project_keeps_its_results() {
            const folder = copyOf("");
            linkedOutside(folder);
            open(folder);
            const template = patterns();
            fit();
            Session.project.includeDataOnSave = "linked";
            save();
            const fitted = patterns();
            Session.closeProject();
            verify(TestFiles.readText(folder + "/analysis/results.csv").indexOf("\n../../") >= 0);

            locked = folder;
            verify(TestFiles.setWritable(folder, false));
            open(folder);
            verify(Session.project.path !== folder, "opened as a copy");
            areFitted(patterns(), fitted, template);
        }
    }
}
