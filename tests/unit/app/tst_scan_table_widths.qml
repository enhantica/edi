// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad
import "UiInteraction.js" as Ui

Item {
    id: surface
    width: 900
    height: 600

    Component {
        id: freshDatasets
        DatasetsGroup {
            pageShown: true
            collapsed: false
        }
    }

    TestCase {
        id: test
        name: "ScanTableWidths"
        when: windowShown
        property var table: null
        property var datasets: null
        property var publication: null
        property bool observingWidths: false
        property var repeatedWidthPasses

        Connections {
            target: test.table ? test.table.rowsMirror : null
            function onRowsInserted() { if (test.publication) ++test.publication.inserted; }
            function onRowsRemoved() { if (test.publication) ++test.publication.removed; }
            function onRowsMoved() { if (test.publication) ++test.publication.moved; }
            function onModelReset() { if (test.publication) ++test.publication.reset; }
        }
        Connections {
            target: test.table
            function onRowTextsChanged() {
                if (test.publication && test.table.count > 1000)
                    test.publication.widthInputs.push(test.table.rowTexts.length);
            }
            function onModelRevisionChanged() {
                if (test.publication && test.table.count > 1000)
                    ++test.publication.remeasurements;
            }
        }

        function observedDatasets() {
            const path = "app/qml/Pages/Experiment/DatasetsGroup.qml";
            let source = Probe.readFile(path);
            // Count real reads and font calls in the production width pass, including passes that
            // publish no rowTexts change. Each call still uses the original model and font.
            const start = source.indexOf("function widestText(");
            const end = source.indexOf("readonly property real nameLeast:", start);
            verify(start >= 0 && end > start, "The Datasets group still owns its measured text pass");
            let pass = source.slice(start, end);
            verify(pass.includes("let widest =") && pass.includes("return Math.ceil(widest)") &&
                   pass.includes("group.project.datasets.text(row,"), "The Datasets width-pass observer binds to its real reader and measurement");
            pass = pass.replace(/advance\(/g, "measure(").replace("let widest =",
                "let reads = 0, measures = 0; const measure = text => { ++measures; return advance(text); }; let widest =")
                .replace("group.project.datasets.text(row,", "(++reads, group.project.datasets.text(row,")
                .replace('role) : "";', 'role)) : "";')
                .replace("return Math.ceil(widest)", "group.widthPass(role, cut, count, reads, measures); return Math.ceil(widest)");
            source = (source.slice(0, start) + pass + source.slice(end)).replace("id: group",
                "id: group\n    signal widthPass(string role, bool cut, int count, int reads, int measures)");
            const group = Qt.createQmlObject(source, surface, Probe.repoUrl(path));
            group.widthPass.connect((role, cut, count, reads, measures) => {
                if (publication && count > 1000)
                    publication.passes.push({role, cut, reads, measures});
            });
            group.width = 630;
            group.pageShown = true;
            group.collapsed = false;
            group.project = Qt.binding(() => Session.project);
            return group;
        }

        function init() {
            Session.closeProject();
            repeatedWidthPasses = [];
        }

        function showDatasets(instrumented) {
            observingWidths = instrumented;
            datasets = instrumented ? observedDatasets() : freshDatasets.createObject(surface, {
                width: 630, project: Qt.binding(() => Session.project)
            });
            verify(datasets !== null, "The Datasets group can be observed");
            table = findChild(datasets, "datasets.list");
            verify(table !== null, "The production Datasets table is present before any rows arrive");
        }

        function cleanup() {
            publication = null;
            Session.closeProject();
            if (datasets)
                datasets.destroy();
            datasets = null;
            table = null;
        }

        function begin(action) {
            publication = {action, inserted: 0, removed: 0, moved: 0, reset: 0,
                           widthInputs: [], remeasurements: 0, passes: []};
        }

        function finish() {
            const receipt = publication;
            publication = null;
            receipt.cachedNameWidths = (table.rowWidths.name ?? []).length;
            const shapeChanges = rowSignals(receipt);
            verify(shapeChanges > 0 && shapeChanges <= 2, "A scan change publishes neighbouring rows in groups: " + receipt.action);
            if (observingWidths)
                checkBound(receipt);
            return receipt;
        }

        function openEmptyProject() {
            const folder = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "width-project");
            verify(Session.createProject("width-scan", "Generated scan width gate"), Session.lastError);
            verify(Session.project.createExperiment(), Session.project.lastError);
            ready();
            verify(Session.saveAs(folder) || Session.lastError === "", Session.lastError);
            tryVerify(() => !Session.needsSaveAs && SettingsProof.sameExistingPath(Session.projectLocation, SettingsProof.localPath(folder)) &&
                Session.projectDirectoryExists(Session.projectLocation), 15000,
                "Save As publishes the empty scan project at the chosen location");
            return folder;
        }

        function ready() {
            tryVerify(() => Session.project.readyForEdit(), 15000, "The project is ready for its next action");
        }

        function fileStem(name) {
            return name === "small" ? "width-small" : "wide-measurements-for-an-independent-scan";
        }

        function load(name) {
            const project = Session.project;
            const path = Qt.resolvedUrl("../../fixtures/table_widths/" + name + "/" + fileStem(name) + ".h5");
            MeasuredLoad.run(this, null, project, () => {
                verify(project.loadDatasets(project.currentExperiment, [path], true, false), project.lastError);
            });
        }

        function inspect(name, count, level, selected) {
            const project = Session.project;
            verify(project.scan, "The measured-data route publishes a sequential scan");
            tryCompare(table, "count", count, 15000, "The real Datasets table shows all scan rows");
            compare(project.datasets.count, count, "The project model holds every generated dataset");
            tryCompare(project, "currentDatasetIndex", selected, 5000, "The dataset selection is kept");
            compare(table.currentRow, selected, "The table marks the kept selection");
            tryCompare(table, "rowsRead", 200, 5000, "The width sampler uses its complete bounded scan sample");
            const sample = Array.from({length: table.rowsRead}, (_, place) => table.readPlace(place));
            const ends = Array.from({length: 100}, (_, place) => place)
                .concat(Array.from({length: 100}, (_, place) => count - 100 + place));
            compare(sample, ends, "The actual width sampler uses the first and last hundred names and files");
            const keys = Array.from({length: count}, (_, row) => fileStem(name) + "_" + row);
            compare(Array.from({length: count}, (_, row) => project.datasets.text(row, "file")), keys,
                    "Every pattern's file key keeps its source order: " + name);
            compare(Array.from({length: count}, (_, row) => project.datasets.text(row, "name")), keys,
                    "Every dataset has the independently generated ordered key: " + name);
            tryVerify(() => Probe.rows(project.currentExperiment.pattern).some(row =>
                row.x === 20 && row.intensityMeas === level + selected % 251), 15000,
                "The selected row exposes the generated counts for its pattern");
        }

        function changes(action, name, count, level, selected, edit) {
            ready();
            begin(action);
            edit();
            inspect(name, count, level, selected);
            ready();
            return finish();
        }

        function undoAndRedo(name, count, level) {
            const project = Session.project;
            // ADR-0149 §7: only the first load is undoable. Check Undo on that load,
            // then Redo its whole scan before replacing it with the other file.
            begin("undo");
            verify(project.canUndo, "The first link has an Undo step");
            project.undo();
            tryVerify(() => !project.scan && project.currentExperiment.calculationOnly, 15000,
                      "Undo of the first link restores the original calculation-only experiment");
            tryCompare(project.datasets, "count", 1, 15000, "Undo restores just the original calculation-only row");
            tryCompare(table, "count", 1, 15000, "The Datasets model retains no linked scan rows after Undo");
            ready();
            const undone = finish();
            verify(project.canRedo, "The first link can be redone");
            const redone = changes("redo", name, count, level, 0, () => project.redo());
            return [undone, redone];
        }

        function cycle(name, count, level, otherName, otherCount, otherLevel) {
            const folder = openEmptyProject();
            const project = Session.project;
            const loaded = changes("load", name, count, level, 0, () => load(name));
            const restored = undoAndRedo(name, count, level);
            const selected = 17;
            project.currentExperimentIndex = selected;
            inspect(name, count, level, selected);
            ready();
            Ui.saveProject(test, Session, "The restored scan is saved before replacing its data");
            // Selections are stored by dataset file name, so reopen before replacing the saved listing.
            Session.project.currentExperimentIndex = selected + 1;
            tryCompare(table, "currentRow", selected + 1, 5000, "The saved project can select the adjoining row");
            Session.project.currentExperimentIndex = selected;
            tryCompare(table, "currentRow", selected, 5000, "The saved project records the row to restore");
            ready();
            const reopened = reopen(folder, name, count, level);
            const replaced = changes("replace", otherName, otherCount, otherLevel, selected, () => load(otherName));
            Session.closeProject();
            tryCompare(table, "count", 0, 5000, "Closing detaches every row before the next scan");
            return {reopened, counts: [loaded].concat(restored, [replaced])};
        }

        function shownWidths(view) {
            return Array.from(view.columnWidths, width => Number(width));
        }

        function freshWidths() {
            const fresh = createTemporaryObject(freshDatasets, surface, {
                project: Session.project, width: datasets.width, x: surface.width
            });
            verify(fresh !== null, "A fresh Datasets group can measure the restored rows independently");
            const reference = findChild(fresh, "datasets.list");
            verify(reference !== null, "The fresh group provides its own real Datasets table");
            tryCompare(reference, "count", table.count, 5000,
                       "The fresh table measures the same complete listing");
            compare(reference.width, table.width, "Both Datasets tables measure the same available width");
            tryVerify(() => reference.laidOut && !reference.refitting && !reference.measureRunning &&
                      shownWidths(reference).every(width => Number.isFinite(width)), 5000,
                      "The new table settles its widths with no previous project layout");
            const expected = shownWidths(reference);
            verify(expected.length > 0 && reference.nameColumnWidth > 0,
                   "Independent layout produces both visible columns and a positive Name width");
            const nameWidth = reference.nameColumnWidth;
            fresh.destroy();
            return {nameWidth, columns: expected};
        }

        function reopen(folder, name, count, level) {
            Session.closeProject();
            tryCompare(table, "count", 0, 5000, "Closing detaches every row before measuring reopen");
            begin("reopen");
            verify(Session.openProject(folder), Session.lastError);
            inspect(name, count, level, 17);
            ready();
            const fresh = freshWidths();
            tryCompare(table, "nameColumnWidth", fresh.nameWidth, 5000,
                       "The reopened Name column matches the freshly measured dataset names");
            tryVerify(() => JSON.stringify(shownWidths(table)) === JSON.stringify(fresh.columns), 5000,
                      "All reopened column widths match a fresh layout of those rows");
            return {result: finish(), nameWidth: fresh.nameWidth};
        }

        function rowSignals(result) {
            return result.inserted + result.removed + result.moved + result.reset;
        }

        function checkBound(result) {
            verify(result.widthInputs.length <= 1 && result.widthInputs.every(size => size <= 200) &&
                   result.cachedNameWidths <= 200, "The published width sample and cache stay bounded: " + result.action);
            verify(result.remeasurements <= 1, "A scan change requests at most one remeasurement: " + result.action);

            const counts = {"name/true": 0, "file/true": 0, "file/false": 0};
            for (const pass of result.passes) {
                const form = pass.role + "/" + pass.cut;
                verify(form in counts, "Only the Name and Data file columns read rows to size their cells: " + form);
                verify(pass.reads <= 200 && pass.measures >= pass.reads && pass.measures <= 2 * pass.reads + 1,
                       "No width pass reads more than 200 texts or repeats their measurements: " + JSON.stringify(pass));
                if (pass.reads > 0)
                    ++counts[form];
            }
            const passes = Object.values(counts);
            if (result.action !== "undo")
                verify(passes.every(count => count > 0), "The observer sees every width form for the large scan: " + result.action);
            const limit = result.action === "replace" || result.action === "undo" ? 3 : 1;
            verify(passes.every(count => count <= limit),
                   "Scan width passes stay within the per-change bound: " + result.action + " " + JSON.stringify(counts));
            if (passes.some(count => count > 1))
                repeatedWidthPasses.push(result.action + " " + JSON.stringify(counts));
        }

        function test_scan_changes_publish_bounded_rows_and_width_work() {
            showDatasets(true);
            const smaller = cycle("small", 1201, 100, "large", 4097, 500);
            const larger = cycle("large", 4097, 500, "small", 1201, 100);
            for (let index = 0; index < smaller.counts.length; ++index) {
                const small = smaller.counts[index];
                const large = larger.counts[index];
                compare(rowSignals(large), rowSignals(small),
                        "Row signal counts are independent of scan length for " + small.action);
                compare(large.widthInputs, small.widthInputs,
                        "Width-pass input counts are independent of scan length for " + small.action);
            }
            const shortNames = smaller.reopened;
            const longNames = larger.reopened;
            verify(longNames.nameWidth > shortNames.nameWidth,
                   "The longer reopened names require more room, so the short scan's widths cannot pass");
            compare(rowSignals(longNames.result), rowSignals(shortNames.result),
                    "Reopening either scan emits the same bounded number of row signals");
            compare(repeatedWidthPasses, [], "Undo and replacement measure each Name and Data file width once");
        }

        function redoWidths() {
            showDatasets(false);
            const widths = [];
            for (const [name, count, level] of [["small", 1201, 100], ["large", 4097, 500]]) {
                Session.closeProject();
                tryCompare(table, "count", 0, 5000, "Closing detaches the previous scan before a new Redo check");
                openEmptyProject();
                changes("load", name, count, level, 0, () => load(name));
                const widthAfterLoad = table.nameColumnWidth;
                undoAndRedo(name, count, level);
                const fresh = freshWidths();
                tryVerify(() => table.laidOut && !table.refitting && !table.measureRunning, 5000,
                          "The restored table settles before measuring its widths");
                widths.push({nameWidth: table.nameColumnWidth, widthAfterLoad,
                             columns: shownWidths(table), fresh});
            }
            return widths;
        }

        function test_redo_restores_dataset_column_widths() {
            const widths = redoWidths();
            for (const row of widths) {
                if (row.nameWidth !== row.fresh.nameWidth)
                    verify(row.nameWidth >= 39 && row.nameWidth <= 42 && row.nameWidth < row.widthAfterLoad && row.nameWidth < row.fresh.nameWidth,
                           "A Redo width mismatch is the observed shrink of the Name column");
            }
            compare(widths.map(row => row.nameWidth), widths.map(row => row.fresh.nameWidth),
                    "Redo restores the dataset Name columns to their freshly measured widths");
        }

        function test_redo_restores_data_file_column_widths() {
            const widths = redoWidths();
            const dataFileColumn = 4;
            for (const row of widths) {
                const width = row.columns[dataFileColumn];
                const expected = row.fresh.columns[dataFileColumn];
                if (width !== expected)
                    verify(width >= 55 && width <= 58 && expected > width,
                           "A Redo width mismatch is the observed shrink of the Data file column");
            }
            compare(widths.map(row => row.columns[dataFileColumn]),
                    widths.map(row => row.fresh.columns[dataFileColumn]),
                    "Redo restores the dataset Data file columns to their freshly measured widths");
        }

        function test_redo_preserves_columns_other_than_name_and_file() {
            const widths = redoWidths();
            const other = columns => columns.filter((width, column) => column !== 3 && column !== 4);
            compare(widths.map(row => other(row.columns)), widths.map(row => other(row.fresh.columns)),
                    "Redo preserves all columns other than Name and Data file");
        }
    }
}
