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

    DatasetsGroup {
        id: datasets
        width: 630
        project: Session.project
        pageShown: true
        collapsed: false
    }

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
        property var publication: null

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
                if (test.publication && test.table.count > 1000) {
                    const receipt = test.publication;
                    const count = test.table.count;
                    // Width bindings follow the row publication. Read the actual sampler after it has settled.
                    Qt.callLater(() => {
                        if (test.publication === receipt) {
                            test.compare(test.table.count, count, "The width sample belongs to the published scan");
                            receipt.widthInputs.push(test.table.rowsRead);
                        }
                    });
                }
            }
        }

        function init() {
            Session.closeProject();
            table = findChild(datasets, "datasets.list");
            verify(table !== null, "The production Datasets table is present before any rows arrive");
        }

        function cleanup() {
            publication = null;
            Session.closeProject();
        }

        function openEmptyProject() {
            const folder = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "width-project");
            verify(Session.createProject("width-scan", "Generated scan width gate"), Session.lastError);
            verify(Session.project.createExperiment(), Session.project.lastError);
            ready();
            verify(Session.saveAs(folder) || Session.lastError === "", Session.lastError);
            tryVerify(() => !Session.needsSaveAs && Session.projectLocation === SettingsProof.localPath(folder) &&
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
            publication = {action, inserted: 0, removed: 0, moved: 0, reset: 0, widthInputs: []};
            edit();
            inspect(name, count, level, selected);
            ready();
            const receipt = publication;
            publication = null;
            checkBound(receipt);
            return receipt;
        }

        function undoAndRedo(name, count, level) {
            const project = Session.project;
            // ADR-0149 §7: only the first load is undoable. Check Undo on that load,
            // then Redo its whole scan before replacing it with the other file.
            publication = {action: "undo", inserted: 0, removed: 0, moved: 0, reset: 0, widthInputs: []};
            verify(project.canUndo, "The first link has an Undo step");
            project.undo();
            tryVerify(() => !project.scan && project.currentExperiment.calculationOnly, 15000,
                      "Undo of the first link restores the original calculation-only experiment");
            tryCompare(project.datasets, "count", 1, 15000, "Undo restores just the original calculation-only row");
            tryCompare(table, "count", 1, 15000, "The Datasets model retains no linked scan rows after Undo");
            ready();
            const undone = publication;
            publication = null;
            checkBound(undone);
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
            publication = {action: "reopen", inserted: 0, removed: 0, moved: 0, reset: 0, widthInputs: []};
            verify(Session.openProject(folder), Session.lastError);
            inspect(name, count, level, 17);
            ready();
            const fresh = freshWidths();
            tryCompare(table, "nameColumnWidth", fresh.nameWidth, 5000,
                       "The reopened Name column matches the freshly measured dataset names");
            tryVerify(() => JSON.stringify(shownWidths(table)) === JSON.stringify(fresh.columns), 5000,
                      "All reopened column widths match a fresh layout of those rows");
            const result = publication;
            publication = null;
            checkBound(result);
            return {result, nameWidth: fresh.nameWidth};
        }

        function rowSignals(result) {
            return result.inserted + result.removed + result.moved + result.reset;
        }

        function checkBound(result) {
            const detail = JSON.stringify(result);
            const shapeChanges = rowSignals(result);
            verify(shapeChanges > 0 && shapeChanges <= 2, "A scan change publishes neighbouring rows in groups: " + detail);
            if (result.action === "undo")
                compare(result.widthInputs.length, 0, "Undo to the empty experiment does no scan width pass: " + detail);
            else if (result.action === "redo" || result.action === "reopen")
                verify(result.widthInputs.length <= 1, "Restoring the same scan needs at most one width pass: " + detail);
            else
                compare(result.widthInputs.length, 1, "One width pass per scan change: " + detail);
            for (const inputs of result.widthInputs)
                verify(inputs > 0 && inputs <= 200, "At most 200 names or files supply a width pass: " + detail);
        }

        function test_scan_changes_publish_bounded_rows_and_width_work() {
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
        }

        function test_redo_restores_dataset_column_widths() {
            const names = [], expected = [];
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
                const nameWidth = table.nameColumnWidth;
                if (nameWidth === fresh.nameWidth)
                    compare(shownWidths(table), fresh.columns, "Redo matches all freshly measured column widths");
                else
                    verify(nameWidth < widthAfterLoad && nameWidth < fresh.nameWidth,
                           "A Redo width mismatch is the observed shrink of the Name column");
                names.push(nameWidth);
                expected.push(fresh.nameWidth);
            }
            compare(names, expected, "Redo restores the dataset Name columns to their freshly measured widths");
        }
    }
}
