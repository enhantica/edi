// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtTest

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app

// A table whose numbers narrow to fit still ends at its right edge: the pixels its whole-pixel columns leave go to the
// last data column, so the row's button does not stop short of the edge (T3).
Item {
    id: root

    width: 600
    height: 400

    DataTable {
        id: table

        width: 400
        height: 150
        columnKinds: ["index", "value", "value", "value", "value", "value", "value", "control"]
        sourceModel: ListModel {
            ListElement {
                amount: "0.12345"
            }
            ListElement {
                amount: "0.54321"
            }
        }
        header: EaComponents.ListViewHeader {
            Repeater {
                model: 8
                delegate: EaComponents.ListViewLabel {
                    required property int index
                    text: index > 0 && index < 7 ? "v" : ""
                }
            }
        }
        delegate: TableRow {
            id: row

            required property string amount

            Repeater {
                model: 8
                delegate: EaComponents.ListViewLabel {
                    required property int index
                    text: index === 0 ? row.index + 1 : index < 7 ? row.amount : ""
                }
            }
        }
    }

    DataTable {
        id: named

        property string title: "v"

        y: 160
        width: 400
        height: 40
        columnKinds: ["index", "name", "value", "control"]
        sourceModel: ListModel {
            ListElement {
                amount: "0.12345"
            }
        }
        header: EaComponents.ListViewHeader {
            Repeater {
                model: 4
                delegate: EaComponents.ListViewLabel {
                    required property int index
                    text: index === 2 ? named.title : ""
                }
            }
        }
        delegate: TableRow {
            id: namedRow

            required property string amount

            Repeater {
                model: 4
                delegate: EaComponents.ListViewLabel {
                    required property int index
                    text: index === 0 ? namedRow.index + 1 : index < 3 ? namedRow.amount : ""
                }
            }
        }
    }

    // Its columns can change places, as a generated table's do when a block names them in another order.
    DataTable {
        id: ordered

        property var names: ["note", "amount"]
        // How often a frame showed a text cut.
        property int cutFrames: 0

        y: 210
        width: 500
        height: 150
        columnNames: names
        columnKinds: ["index"].concat(names.map(() => "name"), "control")
        sourceModel: ListModel {
            id: orderedRows
        }
        function fill(): void {
            const rows = [];
            for (let row = 0; row < 900; ++row)
                rows.push({
                    note: row === 2 ? "a_name_much_longer_than_the_other_column" : "n",
                    amount: "0.5"
                });
            orderedRows.clear();
            orderedRows.append(rows);
        }
        header: EaComponents.ListViewHeader {
            Repeater {
                model: 4
                delegate: EaComponents.ListViewLabel {
                    required property int index
                    text: ordered.names[index - 1] ?? ""
                }
            }
        }
        delegate: TableRow {
            id: orderedRow

            required property string note
            required property string amount

            Repeater {
                model: 4
                delegate: EaComponents.ListViewLabel {
                    required property int index
                    elide: Text.ElideRight
                    text: index === 0 ? orderedRow.index + 1 : orderedRow[ordered.names[index - 1]] ?? ""
                    onTruncatedChanged: ordered.cuts += truncated ? 1 : -1
                    Component.onDestruction: if (truncated)
                        --ordered.cuts
                }
            }
        }
        property int cuts: 0
        FrameAnimation {
            running: true
            onTriggered: if (ordered.opacity > 0 && ordered.cuts > 0)
                ++ordered.cutFrames
        }
    }

    NumberLabel {
        id: exponentCell

        y: table.height
        width: 40
        number: "-2.6×10⁻⁴"
    }

    FontMetrics {
        id: displayedNumber
        font: exponentCell.font
    }

    TestCase {
        name: "TableNarrowEdge"
        when: windowShown

        function laidOut(): bool {
            return table.columnWidths.length === 8 && table.columnWidths.every(width => width > 0);
        }
        function rowEnd(): real {
            return table.columnWidths.reduce((sum, width) => sum + width, 0) + 7 * EaStyle.Sizes.tableColumnSpacing + 2 * table.rowPadding;
        }
        function test_the_row_ends_at_the_edge_at_every_width() {
            tryVerify(laidOut);
            for (const width of [390, 391, 392, 393, 394, 395, 396, 397, 398, 399]) {
                table.width = width;
                tryVerify(() => Math.abs(rowEnd() - width) < 0.01, 1000, `the row ends at ${rowEnd()} of ${width}`);
                // The numbers before the last one stay equally wide (T5).
                for (let column = 2; column < 6; ++column)
                    compare(table.columnWidths[column], table.columnWidths[1]);
                // What the last one is wider is spare, not room for its number.
                compare(table.fillerWidth, table.columnWidths[6] - table.columnWidths[1]);
            }
        }

        // A title that takes another form, as it does when the table's width changes, makes no row again.
        function test_another_title_measures_no_row() {
            tryVerify(() => named.fittedWidths.length === 4 && named.fittedWidths[1] > 0 && !named.measureRunning && !named.refitting);
            wait(50);
            const run = named.measureRun;
            const before = named.fittedWidths[2];
            named.title = "a title wider than the numbers";
            tryVerify(() => named.fittedWidths[2] > before);
            wait(50);
            compare(named.measureRun, run);
        }

        // Columns in another order never show a text in the width of the column that was there before.
        function test_another_order_cuts_no_text() {
            ordered.fill();
            tryVerify(() => ordered.drawn && ordered.count === 900 && !ordered.measureRunning && !ordered.refitting, 20000);
            wait(100);
            const before = Array.from(ordered.columnWidths);
            verify(before[1] > before[2], "the long name's column is the wider");
            ordered.cutFrames = 0;
            ordered.names = ["amount", "note"];
            ordered.fill();
            tryVerify(() => ordered.drawn && ordered.columnWidths[2] > ordered.columnWidths[1] && !ordered.measureRunning && !ordered.refitting, 20000);
            wait(100);
            compare(ordered.cuts, 0);
            compare(ordered.cutFrames, 0, "frames with a text cut");
        }

        function test_signed_exponent_fits_a_narrow_cell() {
            tryCompare(exponentCell, "text", "-2.6×10⁻⁴");
            verify(NumberText.renderedWidth(exponentCell.text, displayedNumber) <= exponentCell.width - exponentCell.leftPadding - exponentCell.rightPadding + 0.5);
        }
    }
}
