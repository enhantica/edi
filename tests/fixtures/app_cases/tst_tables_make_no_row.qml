// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// Atom sites and a generated table name the texts of their columns (edi ADR-0105): the widths come from the model, as
// wide as the drawn cells ask for, and no row is made beside the view to measure them.
Item {
    id: root

    width: 700
    height: 600

    AtomSitesGroup {
        id: group
        width: 624
    }
    GeneratedGroup {
        id: generated
        y: 300
        width: 624
        categoryId: "excluded_region"
    }

    TestCase {
        name: "TablesMakeNoRow"
        when: windowShown

        function cleanup() {
            group.structure = null;
            generated.source = null;
            Session.closeProject();
        }
        function test_a_generated_table_fits_its_drawn_cells() {
            verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
            generated.source = Session.project.currentExperiment.text;
            tryVerify(() => ItemLocator.findUnder(generated, "generated.excluded_region.list") !== null);
            const table = ItemLocator.findUnder(generated, "generated.excluded_region.list");
            tryVerify(() => table.drawn && !table.refitting && table.count > 0 && table.itemAtIndex(table.count - 1) !== null);
            wait(50);
            compare(table.measureRun, 0, "no row is made to be measured");
            const rows = [];
            for (let row = 0; row < table.count; ++row)
                rows.push(table.itemAtIndex(row));
            fuzzyCompare(table.contentWidths[1], table.fitColumns(rows)[1], 1, "the ID");
        }
        function test_the_columns_fit_the_drawn_cells_data() {
            return [
                {
                    tag: "letters of a list",
                    project: "pd-neut-cwl_lbco-hrpt"
                },
                {
                    tag: "longer positions",
                    project: "pd-neut-cwl_y2o3-spodi"
                }
            ];
        }
        function test_the_columns_fit_the_drawn_cells(data) {
            verify(Session.openProject(Qt.resolvedUrl(`../../../docs/user/cli/${data.project}/project`)), Session.lastError);
            group.structure = Session.project.currentStructure;
            const table = ItemLocator.findUnder(group, "atomSites.list");
            verify(table);
            tryVerify(() => table.drawn && !table.refitting && table.count === group.sites.count && table.itemAtIndex(table.count - 1) !== null);
            wait(50);
            compare(table.measureRun, 0, "no row is made to be measured");
            const rows = [];
            for (let row = 0; row < table.count; ++row)
                rows.push(table.itemAtIndex(row));
            const declared = [table.contentWidths[1], table.contentWidths[6]];
            const drawn = table.fitColumns(rows);
            // Within a pixel: an input rounds its width with its caret's room, the table without it.
            fuzzyCompare(declared[0], drawn[1], 1, "the label");
            fuzzyCompare(declared[1], drawn[6], 1, "the Wyckoff position");
            for (let row = 0; row < table.count; ++row) {
                const label = ItemLocator.findUnder(table, `atomSite.label.${row}`);
                verify(label.contentWidth <= label.width - label.leftPadding - label.rightPadding, `the label of row ${row} is whole`);
                const box = ItemLocator.findUnder(table, `atomSite.wyckoffLetter.${row}`);
                verify(box.visible && box.width >= box.fittedWidth, `the position of row ${row} is whole`);
            }
            // A longer label widens its column, again without a row.
            const before = table.fittedWidths[1];
            verify(group.sites.setText(0, "label", "A_much_longer_label"), Session.lastError);
            tryVerify(() => table.fittedWidths[1] > before);
            compare(table.measureRun, 0);
        }
    }
}
