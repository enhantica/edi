// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app
import edi.app.test

// A table that is taken down lets go of its rows, also of one that is half gone itself: that once closed the app.
TestCase {
    id: test

    name: "TableGoesBeforeItsRows"
    when: windowShown
    width: 600
    height: 400
    visible: true

    ListModel {
        id: values

        Component.onCompleted: {
            for (let row = 0; row < 6; ++row)
                append({
                    name: `row ${row}`
                });
        }
    }
    Component {
        id: made

        DataTable {
            width: 400
            sourceModel: values
            columns: [-1]
            delegate: TableRow {
                required property string name

                CellLabel {
                    text: name
                }
            }
        }
    }

    function rowsOf(table) {
        return Array.from(table.contentItem.children).filter(item => item.styledBy !== undefined);
    }
    function test_table_goes_data() {
        return [
            {
                tag: "whole rows",
                half: false
            },
            {
                tag: "rows without their animations",
                half: true
            }
        ];
    }
    function test_table_goes(data) {
        const table = made.createObject(test);
        verify(table);
        tryVerify(() => rowsOf(table).length === 6);
        const rows = rowsOf(table);
        const height = rows[0].height;
        verify(height > 0);
        for (const row of rows) {
            compare(row.listView, table);
            if (data.half)
                verify(TestAnimations.remove(row) > 0);
        }
        // The rows are kept longer than their table, to read what it left in them.
        const seen = [];
        rows[0].listViewChanged.connect(() => seen.push(rows[0].listView, rows[0].height));
        table.destroy();
        wait(0);
        compare(seen.length, 2);
        compare(seen[0], null);
        compare(seen[1], height);
    }
}
