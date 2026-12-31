// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

// The bookkeeping a mode CIF carries for ISODISTORT (mode norms, deltamoments, moment formulas, the mode matrix) is
// read on Info, with the app's column labels and numbers in their display format, and the magnetic group's symbols
// show a dash where crysta's table has none, never an empty box (the owner, 2026-12-11).
Item {
    id: root

    width: 1400
    height: 900

    TestCase {
        name: "ModeBookkeepingOnInfo"
        when: windowShown

        readonly property int tierRole: Qt.UserRole + 2

        Component {
            id: tableComponent
            GeneratedCategory {}
        }
        Component {
            id: symbolsComponent
            MagneticSymbolsGroup {}
        }

        function cleanupTestCase() {
            Session.closeProject();
        }

        function modeStructure() {
            verify(FixedExamples.fixture(Session, "pd-neut-cwl_ho2banio5-d1b"), Session.lastError);
            const project = Session.project;
            for (let i = 0; i < project.structures.count; ++i) {
                project.currentStructureIndex = i;
                const structure = project.currentStructure;
                if (structure && structure.categories.contains("iso_magneticmodenorm"))
                    return structure;
            }
            fail("the example has a structure with ISODISTORT's mode norms");
        }

        function tierOf(categories, id) {
            for (let row = 0; row < categories.rowCount(); ++row) {
                const index = categories.index(row, 0);
                if (categories.data(index, Qt.UserRole + 1) === id)
                    return categories.data(index, tierRole);
            }
            return "";
        }

        function test_bookkeeping_is_on_info() {
            const structure = modeStructure();
            for (const id of ["iso_magneticmodenorm", "iso_deltamoment", "iso_moment", "iso_magneticmodematrix"]) {
                if (structure.categories.contains(id))
                    compare(tierOf(structure.categories, id), "Info", `${id} is read on Info`);
            }
        }

        function test_mode_norms_read_as_a_table() {
            const structure = modeStructure();
            const table = createTemporaryObject(tableComponent, root, {
                source: structure.text,
                categoryId: "iso_magneticmodenorm"
            });
            verify(table);
            verify(table.output, "mode norms are read, not edited");
            compare(table.labels, ["ID", "Norm"], "the column labels of app/data/labels.tsv");
            const value = table.cells.find(cell => cell.uid === "iso_magneticmodenorm.value");
            verify(value, "the norm column is the dictionary's item");
            compare(value.kind, "number");
            verify(table.rowCount > 0);
            const written = table.value(0, value.column);
            const shown = Session.display(value.uid, Number(written));
            verify(shown.length < written.length, `the norm ${written} shows in its display format, not as ${shown}`);
        }

        function test_symbols_never_blank() {
            const structure = modeStructure();
            const symbols = createTemporaryObject(symbolsComponent, root, {
                structure: structure
            });
            verify(symbols);
            const field = name => findChild(symbols, `magneticSymbols.${name}`);
            // crysta's table gives 14.80 no UNI symbol and has no Litvin numbers.
            compare(field("nameUni").fieldValue, "—");
            compare(field("pointGroupLitvin").fieldValue, "—");
            compare(field("nameOg").fieldValue, "P_2a2_1/c");
            const og = findChild(symbols, "magneticSymbols.nameOg.rich");
            verify(og && og.visible, "the OG symbol is drawn as rich text");
            compare(og.text, "P<sub>2a</sub>2<sub>1</sub>/c");
        }
    }
}
