// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad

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
                if (test.publication && test.table.count > 1000)
                    test.publication.widthInputs.push(test.table.rowTexts.length);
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

        function cycle(name, count, level, otherName, otherCount, otherLevel) {
            const folder = openEmptyProject();
            const loaded = changes("load", name, count, level, 0, () => load(name));
            const selected = 17;
            Session.project.currentExperimentIndex = selected;
            inspect(name, count, level, selected);
            const replaced = changes("replace", otherName, otherCount, otherLevel, selected, () => load(otherName));
            const undone = changes("undo", name, count, level, selected, () => Session.project.undo());
            verify(Session.save(), Session.lastError);
            // Record an explicit selection on the saved folder before closing and reopening it.
            Session.project.currentExperimentIndex = selected + 1;
            tryCompare(table, "currentRow", selected + 1, 5000, "The saved project can select the adjoining row");
            Session.project.currentExperimentIndex = selected;
            tryCompare(table, "currentRow", selected, 5000, "The saved project records the row to restore");
            ready();
            Session.closeProject();
            tryCompare(table, "count", 0, 5000, "Closing detaches every row before measuring reopen");
            return {folder, counts: [loaded, replaced, undone]};
        }

        function shownWidths(view) {
            return Array.from(view.columnWidths, width => Number(width));
        }

        function checkFreshWidths() {
            const fresh = createTemporaryObject(freshDatasets, surface, {
                project: Session.project, width: datasets.width, x: surface.width
            });
            verify(fresh !== null, "A new Datasets group can measure the reopened project's rows independently");
            const reference = findChild(fresh, "datasets.list");
            verify(reference !== null, "The fresh group provides its own real Datasets table");
            tryCompare(reference, "count", table.count, 5000,
                       "The fresh table measures the same complete reopened listing");
            tryVerify(() => reference.laidOut && !reference.refitting && !reference.measureRunning &&
                      shownWidths(reference).every(width => Number.isFinite(width)), 5000,
                      "The new table settles its widths with no previous project layout");
            const expected = shownWidths(reference);
            verify(expected.length > 0 && reference.nameColumnWidth > 0,
                   "Independent layout produces both visible columns and a positive Name width");
            const nameWidth = reference.nameColumnWidth;
            tryCompare(table, "nameColumnWidth", nameWidth, 5000,
                       "The reopened Name column matches the freshly measured dataset names");
            tryVerify(() => JSON.stringify(shownWidths(table)) === JSON.stringify(expected), 5000,
                      "All reopened column widths match a fresh layout of the reopened rows");
            fresh.destroy();
            return nameWidth;
        }

        function reopen(folder, name, count, level) {
            Session.closeProject();
            tryCompare(table, "count", 0, 5000, "Closing detaches every row before measuring reopen");
            publication = {action: "reopen", inserted: 0, removed: 0, moved: 0, reset: 0, widthInputs: []};
            verify(Session.openProject(folder), Session.lastError);
            inspect(name, count, level, 17);
            ready();
            const nameWidth = checkFreshWidths();
            const result = publication;
            publication = null;
            checkBound(result);
            return {result, nameWidth};
        }

        function rowSignals(result) {
            return result.inserted + result.removed + result.moved + result.reset;
        }

        function checkBound(result) {
            const detail = JSON.stringify(result);
            const shapeChanges = rowSignals(result);
            verify(shapeChanges > 0 && shapeChanges <= 2, "A scan change publishes neighbouring rows in groups: " + detail);
            if (result.action === "reopen")
                verify(result.widthInputs.length <= 1, "Reopen needs at most one width pass: " + detail);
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
            const shortNames = reopen(smaller.folder, "small", 1201, 100);
            const longNames = reopen(larger.folder, "large", 4097, 500);
            verify(longNames.nameWidth > shortNames.nameWidth,
                   "The longer reopened names require more room, so the short scan's widths cannot pass");
            compare(rowSignals(longNames.result), rowSignals(shortNames.result),
                    "Reopening either scan emits the same bounded number of row signals");
        }
    }
}
