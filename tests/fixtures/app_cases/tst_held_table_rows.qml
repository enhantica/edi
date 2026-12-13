// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// A table's rows while it is not shown: the source's changes are held, and the rows catch up once when it is shown
// again (a fit changing the experiments table behind another page).
Item {
    id: root

    width: 600
    height: 400

    ListModel {
        id: source

        ListElement {
            name: "a"
        }
        ListElement {
            name: "b"
        }
    }

    ListModelMirror {
        id: mirror

        property int changes: 0
        property int inserts: 0
        property int resets: 0

        source: source
        onDataChanged: changes++
        onRowsInserted: inserts++
        onModelReset: resets++
    }

    Column {
        Repeater {
            id: rows

            model: mirror

            Text {
                required property string name

                text: name
            }
        }
    }

    Item {
        id: hiddenPage

        visible: false

        DataTable {
            id: table

            sourceModel: source
        }
    }

    TestCase {
        name: "HeldTableRows"
        when: windowShown

        function init() {
            mirror.held = false;
            source.clear();
            source.append({ "name": "a" });
            source.append({ "name": "b" });
            mirror.changes = 0;
            mirror.inserts = 0;
            mirror.resets = 0;
        }

        function test_held_rows_change_nothing_until_released() {
            mirror.held = true;
            for (let i = 0; i < 5; ++i)
                source.setProperty(0, "name", `a${i}`);
            source.append({ "name": "c" });
            compare(mirror.changes, 0, "no change reaches the views while held");
            compare(mirror.inserts, 0);
            compare(mirror.count, 2, "the views keep the rows they were told of");
            compare(rows.itemAt(0).text, "a");

            mirror.held = false;
            compare(mirror.changes, 1, "one catch-up for every held change");
            compare(mirror.inserts, 1);
            compare(mirror.resets, 0, "the rows' delegates are kept");
            compare(mirror.count, 3);
            compare(rows.itemAt(0).text, "a4");
            compare(rows.itemAt(2).text, "c");
        }

        function test_unchanged_rows_are_not_announced_on_release() {
            mirror.held = true;
            mirror.held = false;
            compare(mirror.changes, 0);
            compare(mirror.inserts, 0);
        }

        function test_rows_removed_while_held_go_on_release() {
            mirror.held = true;
            source.remove(1);
            compare(mirror.count, 2);
            mirror.held = false;
            compare(mirror.count, 1);
            compare(rows.count, 1);
        }

        function test_a_hidden_table_holds_its_rows() {
            verify(table.rowsMirror.held, "a table on a hidden page holds its rows");
            hiddenPage.visible = true;
            verify(!table.rowsMirror.held);
            hiddenPage.visible = false;
        }
    }
}
