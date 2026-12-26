// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import EasyApplication.Gui.Components as EaComponents
import edi.app

// The Examples list is as tall as its rows after a search, whenever its columns are measured: the rows made outside the
// window for that have no height of their own to give.
Item {
    id: root

    width: 700
    height: 640

    EaComponents.SideBarColumn {
        width: 640
        height: 640

        ExamplesGroup {
            id: group

            collapsed: false
        }
    }

    TestCase {
        name: "ExampleListHeight"
        when: windowShown

        function find(item, name): var {
            if (item.objectName === name)
                return item;
            for (const child of item.children) {
                const found = find(child, name);
                if (found)
                    return found;
            }
            return null;
        }
        function cleanup() {
            Session.examples.searchText = "";
        }
        function test_the_only_row_is_whole() {
            const table = find(group, "examples.list");
            verify(table);
            // Only the rows in view, as in the browser.
            table.cacheBuffer = 0;
            Session.examples.searchText = "lbco-hrpt";
            tryCompare(table, "count", 1);
            tryVerify(() => table.itemAtIndex(0) !== null && table.itemAtIndex(0).height > table.tableRowHeight);
            tryVerify(() => Math.abs(table.height - table.itemAtIndex(0).height) < 0.5);
            // The search's own reading of the heights is over.
            tryVerify(() => Object.keys(table.rowExtras).length === 1);
            const run = table.measureRun;
            table.refit();
            tryVerify(() => table.measureRun > run && !table.measureRunning);
            // What a measured row says is taken up in the next turns.
            wait(200);
            fuzzyCompare(table.height, table.itemAtIndex(0).height, 0.5);
        }
    }
}
