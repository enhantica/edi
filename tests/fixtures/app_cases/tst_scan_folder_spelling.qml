// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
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

        readonly property string examples: "../../../" + ExampleRoots.fixed("pd-neut-cwl_cosio-d20_scan-3f/project")
        readonly property string inside: "experiments/d20_scan"
        readonly property var rowFiles: ["results.csv", "results_experiments.csv", "results-provenance.csv",
            "scan-notes.csv", "results_intensities.csv", "results_intensity_counts.csv"]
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
            tryVerify(() => Session.save() || Session.lastError !== "", 30000);
            compare(Session.lastError, "");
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

        // Every row that names a data file names it in `place`, in `files` results files.
        function rowsName(folder, place, files) {
            let seen = 0;
            for (const name of rowFiles) {
                const lines = TestFiles.readText(folder + "/analysis/" + name).trim().split("\n");
                if (lines.length < 2)
                    continue;
                const names = lines[0].split(",");
                const at = names.indexOf("file_path") >= 0 ? names.indexOf("file_path") : names.indexOf("point");
                for (const line of lines.slice(1)) {
                    const cell = line.split(",")[at];
                    compare(cell.substring(0, cell.lastIndexOf("/")), place, name);
                }
                ++seen;
            }
            compare(seen, files);
        }
        function calculateBy(folder, method) {
            if (method === "rietveld")
                return;
            const file = folder + "/structures/cosio.edi";
            replaced(file, "_cell.length_a ", "_structure.calc_method " + method + "\n\n_cell.length_a ");
            replaced(file, "()", "");
        }
        function showEvery() {
            for (const at of [1, 2, 0]) {
                Session.project.currentExperimentIndex = at;
                settled();
                tryCompare(Session.project, "currentExperimentIndex", at, 10000);
                compare(Session.project.lastError, "");
            }
        }

        function test_a_save_that_copies_the_data_keeps_the_results_data() {
            return [
                {tag: "rietveld", files: 1},
                {tag: "le_bail", files: 3},
                {tag: "pawley", files: 3}
            ];
        }
        function test_a_save_that_copies_the_data_keeps_the_results(row) {
            const folder = copyOf("");
            linkedOutside(folder);
            calculateBy(folder, row.tag);
            open(folder);
            const template = patterns();
            fit();
            showEvery();
            const fitted = patterns();
            Session.project.includeDataOnSave = "all";
            save();
            rowsName(folder, "scans/d20", row.files);
            showEvery();
            areFitted(patterns(), fitted, template);
            Session.closeProject();
            open(folder);
            compare(Session.project.fit.outcome, "success");
            showEvery();
            areFitted(patterns(), fitted, template);
            fit();
            save();
            rowsName(folder, "scans/d20", row.files);
            const again = patterns();
            Session.closeProject();
            open(folder);
            areFitted(patterns(), again, template);
        }

        // One point of a series of joint fits, its data linked from outside the project.
        function jointSeries() {
            const folder = TestFiles.copyFolder(Qt.resolvedUrl("evolution_joint"));
            const data = TestFiles.copyFolder(ExampleRoots.fixedUrl("pd-neut-tof_ncaf-wish-5bank_scan-6p/project/data"));
            const analysis = folder + "/analysis/analysis.edi";
            replaced(analysis, "../../../../" + ExampleRoots.fixed("pd-neut-tof_ncaf-wish-5bank_scan-6p/project/data"),
                     "../../" + data.split("/").slice(-2).join("/"));
            replaced(analysis, '"*_wish', '"*0_wish');
            return folder;
        }

        // Its files are named in results_experiments.csv.
        function test_a_save_that_copies_a_joint_series() {
            const folder = jointSeries();
            open(folder);
            tryVerify(() => Session.project.fit.available, 30000);
            Session.project.fit.start();
            tryVerify(() => Session.project.fit.running, 5000);
            settled();
            compare(Session.project.fit.scanFitted, 1);
            Session.project.includeDataOnSave = "all";
            save();
            compare(Session.project.fit.scanFitted, 1);
            const lines = TestFiles.readText(folder + "/analysis/results_experiments.csv").trim().split("\n");
            const at = lines[0].split(",").indexOf("file_path");
            compare(lines.length, 3);
            for (const line of lines.slice(1))
                verify(line.split(",")[at].startsWith("scans/"), line.split(",")[at]);
            Session.closeProject();
            open(folder);
            compare(Session.project.fit.scanFitted, 1);
        }

        // The dataset shown after the save is read from the copied files, so the project goes on taking edits.
        function test_edits_after_a_save_that_copied_data() {
            const rows = [];
            for (const series of ["joint", "single"])
                for (const place of ["in place", "folder", "zip"])
                    rows.push({tag: series + ", " + place, joint: series === "joint", place: place});
            return rows;
        }
        function test_edits_after_a_save_that_copied(row) {
            const folder = row.joint ? jointSeries() : copyOf("");
            if (!row.joint)
                linkedOutside(folder);
            open(folder);
            tryVerify(() => Session.project.fit.available, 30000);
            Session.project.fit.start();
            tryVerify(() => Session.project.fit.running, 5000);
            settled();
            compare(Session.project.fit.scanFitted, row.joint ? 1 : 3);
            Session.project.includeDataOnSave = "all";
            if (row.place === "in place")
                save();
            else
                verify(Session.saveProjectAs(TestFiles.url(copyOf("/structures") + (row.place === "zip" ? "/saved.zip" : "/saved")),
                                             row.place === "zip", false), Session.lastError);
            settled();
            if (!row.joint)
                showEvery();
            compare(Session.project.lastError, "");
            Session.project.title = "After the save";
            settled();
            compare(Session.project.title, "After the save");
            compare(Session.project.lastError, "");
            save();
        }

        // A run stopped before its first dataset leaves no results, only how it ended.
        function test_the_end_of_a_run_without_results_stays_after_the_copy() {
            const folder = copyOf("");
            linkedOutside(folder);
            open(folder);
            tryVerify(() => Session.project.fit.available, 30000);
            Session.project.fit.start();
            Session.project.fit.cancel();
            settled();
            const outcome = Session.project.fit.outcome;
            verify(outcome !== "" && outcome !== "success", outcome);
            compare(Session.project.fit.scanFitted, 0);
            Session.project.includeDataOnSave = "all";
            save();
            verify(TestFiles.fileCount(folder + "/scans/d20") === 3);
            compare(Session.project.fit.outcome, outcome);
        }

        function test_a_report_after_a_save_that_copied() {
            const folder = copyOf("");
            linkedOutside(folder);
            open(folder);
            fit();
            Session.project.includeDataOnSave = "all";
            save();
            Session.project.report.active = true;
            tryVerify(() => Session.project.report.complete, 60000);
            verify(JSON.stringify(Session.project.report.model).indexOf("3/3") >= 0, "Files fitted: 3/3");
        }

        function test_undo_after_a_save_that_copied() {
            const folder = copyOf("");
            linkedOutside(folder);
            open(folder);
            fit();
            Session.project.includeDataOnSave = "all";
            save();
            verify(Session.project.locateDataFolder(TestFiles.url(copyOf("/" + inside))), Session.project.lastError);
            settled();
            compare(Session.project.fit.scanFitted, 0);
            Session.project.undo();
            settled();
            compare(Session.project.fit.scanFitted, 3);
            rowsName(folder, "scans/d20", 1);
        }

        // The folder an earlier save made is gone, and the scan reads other data.
        function test_other_data_never_takes_the_name_of_the_old() {
            const folder = copyOf("");
            open(folder);
            fit();
            save();
            Session.closeProject();
            nameRows(folder, "scans/d20");
            linkedOutside(folder);
            open(folder);
            compare(Session.project.fit.scanFitted, 0);
            Session.project.includeDataOnSave = "all";
            Session.project.description = "a change to save";
            save();
            compare(TestFiles.fileCount(folder + "/scans/d20"), -1);
            compare(TestFiles.fileCount(folder + "/scans/d20_2"), 3);
            compare(Session.project.fit.scanFitted, 0);
            Session.closeProject();
            open(folder);
            compare(Session.project.fit.scanFitted, 0);
        }

        function test_the_results_are_known_right_after_the_save_data() {
            return [
                {tag: "absolute folder", folder: true},
                {tag: "absolute rows", rows: true}
            ];
        }
        function test_the_results_are_known_right_after_the_save(row) {
            const folder = copyOf("");
            const data = folder + "/" + inside;
            open(folder);
            fit();
            save();
            const fitted = patterns();
            Session.closeProject();
            if (row.rows)
                nameRows(folder, data);
            else
                nameFolder(folder, data);
            open(folder);
            Session.project.includeDataOnSave = "linked";
            Session.project.description = "a change to save";
            save();
            compare(Session.project.fit.scanFitted, 3);
            compare(patterns(), fitted);
            Session.closeProject();
            open(folder);
            compare(Session.project.fit.scanFitted, 3);
        }

        function test_an_archive_keeps_the_results_data() {
            return [
                {tag: "zip", name: "copy.zip"},
                {tag: "h5", name: "copy.h5"}
            ];
        }
        function test_an_archive_keeps_the_results(row) {
            const folder = copyOf("");
            open(folder);
            fit();
            save();
            const fitted = patterns();
            Session.closeProject();
            nameRows(folder, folder + "/" + inside);
            open(folder);
            const archive = copyOf("/structures") + "/" + row.name;
            verify(Session.saveProjectAs(TestFiles.url(archive), true, false), Session.lastError);
            settled();
            Session.closeProject();
            open(archive);
            compare(Session.project.fit.scanFitted, 3);
            compare(patterns(), fitted);
        }

        function test_a_read_only_project_keeps_its_results_data() {
            return [
                {tag: "outside", outside: true},
                {tag: "inside, absolute rows", outside: false},
                {tag: "a name Windows does not allow", outside: true, name: "run_12:30.txt"}
            ];
        }
        function test_a_read_only_project_keeps_its_results(row) {
            const folder = copyOf("");
            if (row.outside)
                linkedOutside(folder);
            if (row.name)
                verify(TestFiles.writeText(folder + "/" + row.name, "notes"));
            open(folder);
            const template = patterns();
            fit();
            Session.project.includeDataOnSave = "linked";
            save();
            const fitted = patterns();
            Session.closeProject();
            if (row.outside)
                verify(TestFiles.readText(folder + "/analysis/results.csv").indexOf("\n../../") >= 0);
            else
                nameRows(folder, folder + "/" + inside);

            locked = folder;
            verify(TestFiles.setWritable(folder, false));
            open(folder);
            verify(Session.project.path !== folder, "opened as a copy");
            areFitted(patterns(), fitted, template);
        }
    }
}
