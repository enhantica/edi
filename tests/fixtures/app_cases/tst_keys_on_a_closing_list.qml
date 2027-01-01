// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtTest

import EasyApplication.Gui.Elements as EaElements

// A drop-down's list fades out after a choice. Keys typed during the fade open the list again or step to another option,
// as they do once it has gone; Return chooses nothing then.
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
    SignalSpy {
        id: chosen

        target: box
        signalName: "activated"
    }

    TestCase {
        name: "KeysOnAClosingList"
        when: windowShown

        function init() {
            tryCompare(box.popup, "visible", false);
            box.currentIndex = 0;
            box.forceActiveFocus(Qt.TabFocusReason);
            chosen.clear();
            // Two down, chosen: the list is still fading when this returns.
            for (const key of [Qt.Key_Space, Qt.Key_Down, Qt.Key_Down, Qt.Key_Return])
                keyClick(key);
            compare(box.currentIndex, 2);
            verify(box.popup.visible, "the list fades out");
        }
        function test_the_next_choice_data() {
            return [
                {
                    "tag": "opened by Space",
                    "keys": [Qt.Key_Space, Qt.Key_Up, Qt.Key_Return],
                    "index": 1,
                    "count": 2
                },
                {
                    "tag": "stepped without the list",
                    "keys": [Qt.Key_Up],
                    "index": 1,
                    "count": 2
                },
                {
                    "tag": "Return twice",
                    "keys": [Qt.Key_Return],
                    "index": 2,
                    "count": 1
                }
            ];
        }
        function test_the_next_choice(row) {
            for (const key of row.keys)
                keyClick(key);
            tryCompare(box.popup, "visible", false);
            compare(box.currentIndex, row.index);
            compare(chosen.count, row.count);
        }
    }
}
