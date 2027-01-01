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

    width: 760
    height: 800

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

    readonly property var ordered: orderedLoader.item

    // Its columns can change places, as a generated table's do when a block names them in another order.
    Item {
        id: orderedGroup

        property bool collapsed: false

        y: 210
        width: 500
        height: 150

        Loader {
            id: orderedLoader
            sourceComponent: Component {
                DataTable {
                    id: orderedTable

                    property int rows: 300
                    property var names: ["note", "amount"]
                    property string mark: ""
                    // The columns' widths, noted at each change.
                    property var layouts: []
                    onColumnWidthsChanged: {
                        const layout = JSON.stringify(Array.from(columnWidths));
                        if (layouts[layouts.length - 1] !== layout)
                            layouts.push(layout);
                    }

                    width: 500
                    height: 150
                    columnKinds: ["index"].concat(names.map(() => "name"), "control")
                    sourceModel: ListModel {
                        id: orderedRows
                    }
                    Component.onCompleted: fill()
                    function fill(): void {
                        const filled = [];
                        for (let row = 0; row < rows; ++row)
                            filled.push({
                                note: row === 2 ? "a_name_much_longer_than_the_other_column" : "n",
                                amount: "0.5"
                            });
                        orderedRows.clear();
                        orderedRows.append(filled);
                    }
                    header: EaComponents.ListViewHeader {
                        Repeater {
                            model: 4
                            delegate: EaComponents.ListViewLabel {
                                required property int index
                                text: index === 1 || index === 2 ? (orderedTable.names[index - 1] === "note" ? "a title as long as many names are" : "v") + orderedTable.mark : ""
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
                                text: index === 0 ? orderedRow?.index + 1 : orderedRow?.[orderedTable.names[index - 1]] ?? ""
                            }
                        }
                    }
                }
            }
        }
    }

    AtomSitesGroup {
        id: atoms
        y: 380
        width: 624
    }

    NumberLabel {
        id: exponentCell

        y: table.height
        width: 60
        number: "-2.61×10⁻⁵"
    }

    NumberLabel {
        id: smallNumberCell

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

        function orderedAtRest(): bool {
            return ordered.count === ordered.rows && !ordered.measureRunning && !ordered.refitting && !ordered.unfitted;
        }
        // Lays the table out with the long name's column first, then notes every layout it takes.
        function startOrdered(): var {
            orderedGroup.collapsed = false;
            ordered.names = ["note", "amount"];
            ordered.fill();
            tryVerify(() => ordered.drawn && orderedAtRest(), 20000);
            wait(100);
            tryVerify(orderedAtRest, 20000);
            verify(ordered.columnWidths[1] > 2 * ordered.columnWidths[2], "the long name's column is the wider");
            ordered.layouts = [];
            return Array.from(ordered.columnWidths);
        }
        // The table made anew for each case.
        function cleanup() {
            orderedLoader.active = false;
            orderedLoader.active = true;
        }
        function longNameLast(): bool {
            return ordered.columnWidths[2] > 2 * ordered.columnWidths[1];
        }
        // Columns in another order keep the widths that were there until their own are measured.
        function test_another_order_waits_for_its_own_widths() {
            startOrdered();
            ordered.names = ["amount", "note"];
            ordered.fill();
            tryVerify(() => longNameLast() && orderedAtRest(), 20000);
            wait(100);
            compare(ordered.layouts.length, 1, JSON.stringify(ordered.layouts));
        }
        // Rows replaced again and again, as a table's are by each change of its block's text, do not keep a measure from
        // ending.
        function test_rows_replaced_again_and_again_get_their_widths() {
            startOrdered();
            ordered.names = ["amount", "note"];
            ordered.fill();
            let replaced = 0;
            const until = Date.now() + 20000;
            while (!longNameLast() && Date.now() < until) {
                wait(100);
                ordered.fill();
                ordered.mark = ordered.mark === "" ? "s" : "";
                ++replaced;
            }
            verify(replaced > 1, "the measure takes longer than the time between two changes");
            verify(longNameLast(), "its own widths while the rows are still replaced");
            ordered.mark = "";
            tryVerify(orderedAtRest, 20000);
            compare(ordered.layouts.length, 1, JSON.stringify(ordered.layouts));
        }
        // A table shown with its first rows' widths, whose columns change places before all its rows are measured.
        function test_another_order_during_the_first_measure() {
            orderedLoader.active = false;
            orderedGroup.collapsed = false;
            orderedLoader.active = true;
            ordered.rows = 900;
            ordered.fill();
            tryVerify(() => ordered.drawn && ordered.measureRunning && ordered.measuredEnough, 20000);
            verify(ordered.columnWidths[1] > 2 * ordered.columnWidths[2]);
            ordered.layouts = [];
            ordered.names = ["amount", "note"];
            ordered.fill();
            ordered.mark = "s";
            wait(200);
            verify(ordered.measureRunning);
            compare(ordered.layouts.length, 0, "layouts while the measure runs");
            // The pass ends, and the rows are measured once more.
            tryVerify(() => longNameLast() && orderedAtRest(), 20000);
            compare(ordered.layouts.length, 1, JSON.stringify(ordered.layouts));
        }
        // A table left while another order is measured, and another title then, keep the old widths too.
        function test_a_table_left_and_shown_again_waits_for_its_own_widths() {
            startOrdered();
            ordered.names = ["amount", "note"];
            ordered.fill();
            tryVerify(() => ordered.measureRunning && ordered.measuredWidths !== null);
            orderedGroup.collapsed = true;
            tryVerify(() => ordered.unfitted);
            ordered.mark = "s";
            wait(100);
            compare(ordered.layouts.length, 0, "layouts while it is not shown");
            orderedGroup.collapsed = false;
            tryVerify(() => longNameLast() && orderedAtRest(), 20000);
            wait(100);
            compare(ordered.layouts.length, 1, JSON.stringify(ordered.layouts));
            ordered.mark = "";
        }

        // The room a cell leaves its number and the mark after it, and where that room ends.
        function roomEndIn(cell: Item): real {
            return cell.width - cell.fullRightPadding + Math.max(0, cell.badgeSpace - AppSizes.tableCellMargin);
        }
        function room(cell: Item): real {
            return roomEndIn(cell) - cell.leftPadding;
        }
        function roomEnd(cell: Item): real {
            return cell.mapToItem(atoms, roomEndIn(cell), 0).x;
        }
        // Atom sites as drawn: its four number columns give their numbers and titles the same room, and what the last is
        // wider stands empty before the row's buttons.
        function test_atom_sites_leaves_the_spare_before_its_buttons() {
            verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
            atoms.structure = Session.project.currentStructure;
            const sites = ItemLocator.findUnder(atoms, "atomSites.list");
            const atRest = () => sites.drawn && sites.count > 0 && sites.itemAtIndex(sites.count - 1) !== null && !sites.measureRunning && !sites.refitting;
            tryVerify(atRest, 5000);
            const cellsOf = row => ["fractX", "fractY", "fractZ", "occupancy"].map(name => ItemLocator.findUnder(sites, `atomSite.${name}.${row}`));
            const shown = cell => cell.shownValue === cell.valueText && cell.contentWidth <= cell.width - cell.leftPadding - cell.fullRightPadding + 0.5;
            let spares = 0;
            for (let width = 540; width <= 560; ++width) {
                sites.width = width;
                tryVerify(() => Math.abs(sites.width - width) < 1 && atRest());
                wait(60);
                for (let row = 0; row < sites.count; ++row) {
                    const cells = cellsOf(row);
                    const spare = cells[3].width - cells[0].width;
                    if (spare > 0.5)
                        ++spares;
                    for (const cell of cells)
                        fuzzyCompare(room(cell), room(cells[0]), 0.01, `the room of a number at ${width}`);
                    // The same margin after the last number as after the others, then the spare.
                    const after = cell => cell.mapToItem(atoms, cell.width, 0).x - roomEnd(cell);
                    fuzzyCompare(after(cells[3]), after(cells[0]) + spare, 0.01, `left out before the buttons at ${width}`);
                }
                const titles = [3, 4, 5, 7].map(column => Array.from(sites.headerItem.contentRowData).filter(cell => cell.width !== undefined)[column]);
                const base = titles[0].rightPadding;
                fuzzyCompare(titles[3].rightPadding, base + titles[3].width - titles[0].width, 0.01, `the title's room at ${width}`);
            }
            verify(spares > 0, "a width left some pixels over");
            sites.width = 740;
            tryVerify(() => sites.width > 700 && atRest());
            wait(60);
            for (let row = 0; row < sites.count; ++row)
                for (const cell of cellsOf(row))
                    verify(shown(cell), `${cell.objectName} shows ${cell.shownValue} of ${cell.valueText}`);
            atoms.structure = null;
            Session.closeProject();
        }

        function test_signed_exponent_fits_a_narrow_cell() {
            tryCompare(exponentCell, "text", "-2.6×10⁻⁵", 5000, "A small number with a power of ten loses a digit to fit its cell");
            verify(NumberText.renderedWidth(exponentCell.text, displayedNumber) <= exponentCell.width - exponentCell.leftPadding - exponentCell.rightPadding + 0.5,
                "The signed exponent is drawn whole inside its cell");
        }

        // A number keeps its font and gives up digits instead (ADR-0017 §21). Where no form of it fits it stays whole.
        function test_a_small_number_gives_up_digits_before_its_font() {
            const room = smallNumberCell.leftPadding + smallNumberCell.rightPadding;
            const needs = text => Math.ceil(NumberText.renderedWidth(text, displayedNumber)) + room;
            const font = smallNumberCell.font.pixelSize;
            smallNumberCell.width = needs("-2.6×10⁻⁴");
            tryCompare(smallNumberCell, "text", "-2.6×10⁻⁴", 5000, "The whole number is shown in a cell it fits");
            smallNumberCell.width = needs("-2.6×10⁻⁴") - 2;
            tryCompare(smallNumberCell, "text", "-0.0003", 5000, "A narrower cell shows the number with fewer digits");
            verify(NumberText.renderedWidth(smallNumberCell.text, displayedNumber) <= smallNumberCell.width - room + 0.5, "The shorter form fits its cell");
            smallNumberCell.width = 40;
            tryCompare(smallNumberCell, "text", "-2.6×10⁻⁴", 5000, "A cell too narrow for every form keeps the whole number");
            compare(smallNumberCell.font.pixelSize, font, "No width makes the digits smaller");
        }
    }
}
