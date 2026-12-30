// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import EasyApplication.Gui.Style as EaStyle
import edi.app

// The column width rule of a data table (ApplicationInfo.tableColumnWidths), asked by hand without a table.
Item {
    id: surface
    width: 800
    height: 600

    // The names the rule reads from the table that asks (DataTable.qml).
    Component {
        id: tableInputs
        Item {
            id: inputs
            property var fittedWidths: []
            property bool equalColumns: false
            property var columns: []
            property var columnTypes: []
            property string defaultColumnType: ""
            property var contentWidths: []
            property bool kindFloors: false
            property var kindHeadings: []
            property var columnKinds: []
            property bool spansWidth: false
            property real rowPadding: 10
            property bool scrollsInSidebar: false
            property bool narrowsFirst: false
            property real maximumTextColumnShare: 0.25
            property real autoColumnPadding: 16
            property var spreadColumns: []
            property int fillerIndex: -1
            property var contentItem: inputs
            property var table: null
            property var columnMinimums: []
            property var columnSamples: ({})
            FontMetrics {
                id: metrics
                font.family: EaStyle.Fonts.fontFamily
                font.pixelSize: EaStyle.Sizes.fontPixelSize
            }
            function ruled() {
                return ApplicationInfo.tableColumnWidths();
            }
            // The narrowest a number column may get (a two-digit decimal and half a cell's padding).
            function leastNumber() {
                return Math.ceil(metrics.advanceWidth("0.1")) + AppSizes.fieldSpacing * 0.5;
            }
        }
    }

    TestCase {
        name: "TableColumnRule"
        when: windowShown
        // The room of a row is its width less two gaps and twice the row padding of 10. The expected
        // widths are worked out from it by hand.
        readonly property real gap: EaStyle.Sizes.tableColumnSpacing

        function table(properties) {
            const made = createTemporaryObject(tableInputs, surface, properties);
            verify(made !== null);
            verify(AppSizes.iconColumnWidth < 80, "The cases take 120 and 200 for wider than an icon column");
            verify(made.leastNumber() < 100, "The cases take 149 and 160 for wider than a two-digit decimal");
            verify(gap < 100, "The cases take 500 for wider than three columns and their gaps");
            return made;
        }
        function sameWidths(actual, expected) {
            verify(actual !== undefined, "The rule answered");
            compare(actual.length, expected.length);
            for (let index = 0; index < expected.length; ++index)
                fuzzyCompare(actual[index], expected[index], 0.001, "column " + index);
        }

        function test_fixed_columns_stay_when_the_table_does_not_span() {
            sameWidths(table({columns: [40, 120, 80], width: 500}).ruled(), [40, 120, 80]);
        }
        function test_spare_width_goes_to_the_text_column() {
            const made = table({
                columns: [40, 120, 80], columnTypes: ["", "text", "number"], spansWidth: true,
                width: 500
            });
            sameWidths(made.ruled(), [40, 120 + Math.floor(500 - gap * 2 - 10 * 2 - 240), 80]);
        }
        function test_without_a_text_column_the_spare_stays_at_the_right() {
            const made = table({
                columns: [40, 120, 80], columnTypes: ["", "number", "number"], spansWidth: true,
                width: 500
            });
            sameWidths(made.ruled(), [40, 120, 80]);
        }
        function test_number_columns_narrow_together() {
            const made = table({
                columns: [40, 200, 200], columnTypes: ["", "number", "number"], spansWidth: true,
                width: 339 + gap * 2 + 20
            });
            sameWidths(made.ruled(), [40, 149, 149]);
        }
        function test_a_table_that_scrolls_sideways_keeps_its_columns() {
            const made = table({
                columns: [40, 200, 200], columnTypes: ["", "number", "number"], spansWidth: true,
                scrollsInSidebar: true, width: 339 + gap * 2 + 20
            });
            sameWidths(made.ruled(), [40, 200, 200]);
            made.narrowsFirst = true;
            sameWidths(made.ruled(), [40, 149, 149]);
        }
        function test_a_kind_of_column_stops_at_its_title() {
            const made = table({
                columns: [40, 200, 200], columnTypes: ["", "value", "uncertainty"],
                kindFloors: true, kindHeadings: [0, 160, 0], spansWidth: true,
                width: 150 + gap * 2 + 20
            });
            sameWidths(made.ruled(), [40, 160, Math.floor(200 - (200 - made.leastNumber()))]);
        }
        function test_fitted_columns_take_their_text_and_the_padding() {
            const made = table({
                columns: [40, -1, -1], fittedWidths: [0, 100.4, 60.2], width: 400 + gap * 2 + 20
            });
            sameWidths(made.ruled(), [40, 117, 77]);
        }
        function test_the_filler_column_takes_the_rest() {
            const made = table({
                columns: [40, -1, -1], fittedWidths: [0, 100.4, 60.2], fillerIndex: 2,
                width: 400 + gap * 2 + 20
            });
            sameWidths(made.ruled(), [40, 117, 243]);
        }
        function test_equal_columns_share_the_room() {
            const made = table({
                columns: [40, -1, -1], fittedWidths: [0, 100, 60], equalColumns: true,
                width: 401 + gap * 2 + 20
            });
            sameWidths(made.ruled(), [40, 180, 180]);
        }
    }
}
