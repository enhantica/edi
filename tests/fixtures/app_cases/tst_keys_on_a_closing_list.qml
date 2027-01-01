// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtTest

import EasyApplication.Gui.Elements as EaElements

import edi.app

// A drop-down's list fades out after a choice. Keys typed during the fade open the list again or step to another option,
// as they do once it has gone; Return chooses nothing then. So too for a long list, whose search field has the focus.
Item {
    id: root

    width: 600
    height: 500

    EaElements.ComboBox {
        id: box

        x: 50
        y: 50
        width: 200
        model: ["one", "two", "three", "four"]
    }
    SearchableComboBox {
        id: longBox

        x: 300
        y: 50
        width: 200
        model: ["one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven", "twelve"]
    }
    SignalSpy {
        id: chosen

        signalName: "activated"
    }

    TestCase {
        name: "KeysOnAClosingList"
        when: windowShown

        function start(box) {
            tryCompare(box.popup, "visible", false);
            box.currentIndex = 0;
            box.forceActiveFocus(Qt.TabFocusReason);
            chosen.target = box;
            chosen.clear();
            keyClick(Qt.Key_Space);
            tryCompare(box.popup, "opened", true);
            // Two down, chosen: the list is still fading when this returns.
            for (const key of [Qt.Key_Down, Qt.Key_Down, Qt.Key_Return])
                keyClick(key);
            compare(box.currentIndex, 2);
            verify(box.popup.visible, "the list fades out");
        }
        function test_the_next_choice_data() {
            const rows = [];
            for (const one of [box, longBox]) {
                const list = one === longBox ? ", long list" : "";
                rows.push({
                    "tag": "opened by Space" + list,
                    "box": one,
                    "keys": [Qt.Key_Space],
                    "listKeys": [Qt.Key_Up, Qt.Key_Return],
                    "index": 1,
                    "count": 2
                }, {
                    "tag": "stepped without the list" + list,
                    "box": one,
                    "keys": [Qt.Key_Up],
                    "index": 1,
                    "count": 2
                }, {
                    "tag": "found by its first letter" + list,
                    "box": one,
                    "keys": ["f"],
                    "index": 3,
                    "count": 2
                }, {
                    "tag": "Return twice" + list,
                    "box": one,
                    "keys": [Qt.Key_Return],
                    "index": 2,
                    "count": 1
                });
            }
            return rows;
        }
        function test_the_next_choice(row) {
            start(row.box);
            for (const key of row.keys)
                keyClick(key);
            if (row.listKeys) {
                tryCompare(row.box.popup, "opened", true);
                for (const key of row.listKeys)
                    keyClick(key);
            }
            tryCompare(row.box.popup, "visible", false);
            compare(row.box.currentIndex, row.index);
            compare(chosen.count, row.count);
        }
    }
}
