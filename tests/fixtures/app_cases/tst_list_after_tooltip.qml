// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtTest

import edi.app

// A drop-down in a dialog that stands above others opens its list over the dialog and takes a choice, also when its
// tooltip was showing.
Item {
    id: root

    width: 1000
    height: 800

    Component {
        id: maker

        AppDialog {
            readonly property Item box: choice

            parent: Overlay.overlay
            width: 700
            height: 500

            MouseArea {
                anchors.fill: parent

                BoundedToolbarComboBox {
                    id: choice

                    x: 200
                    y: 60
                    model: ["one", "two", "three", "Other"]
                    baseToolTip: "Propagation vector"
                    onActivated: index => shownIndex = index
                }
            }
        }
    }
    AppDialog {
        id: asking

        parent: Overlay.overlay
        modal: true
        width: 300
        height: 200
    }

    TestCase {
        name: "ListAfterTooltip"
        when: windowShown

        property string level: ""
        property int delay: 0

        function initTestCase() {
            level = Preferences.toolTipLevel;
            delay = Preferences.toolTipDelay;
            Preferences.toolTipLevel = "All";
            Preferences.toolTipDelay = 0;
        }
        function cleanupTestCase() {
            Preferences.toolTipLevel = level;
            Preferences.toolTipDelay = delay;
        }
        function test_choice_data() {
            const rows = [];
            for (const over of [false, true])
                for (const keys of [false, true])
                    rows.push({
                        tag: `${over ? "opened over a modal dialog" : "modal"}, ${keys ? "keyboard" : "pointer"}`,
                        over,
                        keys
                    });
            return rows;
        }
        function test_choice(row) {
            const dialog = createTemporaryObject(maker, root, {
                modal: !row.over
            });
            if (row.over) {
                asking.open();
                tryCompare(asking, "opened", true);
            }
            dialog.open();
            tryCompare(dialog, "opened", true);
            asking.close();
            tryCompare(asking, "visible", false);
            const box = dialog.box;
            const overlay = asking.parent;
            const shown = () => overlay.children.filter(item => item.visible).length;
            const before = shown();
            mouseMove(root, 5, 5);
            mouseMove(box, box.width / 2, box.height / 2);
            tryVerify(() => shown() === before + 1, 5000, "the tooltip shows");
            if (row.keys) {
                box.forceActiveFocus();
                keyClick(Qt.Key_Space);
            } else {
                mouseClick(box);
            }
            tryCompare(box.popup, "opened", true);
            compare(box.popup.z, dialog.z);
            const list = box.popup.contentItem;
            tryVerify(() => list.itemAtIndex(3) !== null);
            const other = list.itemAtIndex(3);
            mouseClick(other, 20, other.height / 2);
            tryCompare(box.popup, "visible", false);
            compare(box.shownIndex, 3);
            dialog.close();
            tryCompare(dialog, "visible", false);
        }
    }
}
