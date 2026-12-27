// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtTest

import edi.app

// Every status bar item sets its text one status spacing after its icon, the fit area's too, whatever room its value
// keeps for more digits (the owner, 2026-12-11). It keeps that room only while a fit holds it (the owner, 2026-12-20).
Item {
    id: root

    width: 800
    height: 200

    StatusBarItem {
        id: plain

        y: 10
        keyIcon: "ed:structure"
        valueText: "2"
        showKey: false
    }

    // A count that keeps room for three digits and shows one, as the scan's files do.
    FitStatusItem {
        id: counted

        y: 60
        keyIcon: "ed:files-fitted"
        holding: true
        reservedText: "000"
        valueText: "3"
        showKey: false
    }

    FitStatusItem {
        id: timed

        y: 110
        keyIcon: "ed:fit-time"
        holding: true
        reservedText: "000s"
        valueText: "5s"
        showKey: false
    }

    // The same item with no fit running.
    FitStatusItem {
        id: ended

        y: 160
        keyIcon: "ed:fit-time"
        reservedText: "000s"
        valueText: "5s"
        showKey: false
    }

    TestCase {
        name: "StatusBarSpacing"
        when: windowShown

        // The space from the icon's advance to the text's first pixel column, in the item's coordinates.
        function gap(item, value) {
            const icon = item.contentItem.children[0];
            const iconEnd = icon.mapToItem(item, icon.width, 0).x;
            return value.mapToItem(item, 0, 0).x - iconEnd;
        }

        function test_one_icon_text_spacing() {
            const spacing = Math.round(AppSizes.unit * 0.5);
            compare(gap(plain, plain.contentItem.children[2]), spacing);
            for (const item of [counted, timed]) {
                const value = findChild(item, "statusBar.fit.value");
                verify(value.implicitWidth < item.valueSlot, "the value keeps unused room");
                compare(gap(item, value), spacing, item.keyIcon);
            }
            compare(gap(ended, findChild(ended, "statusBar.fit.value")), spacing, "The spacing is the same without the room");
            compare(AppSizes.statusIconSpacing, spacing);
        }

        function test_the_unused_room_keeps_the_width() {
            // The room still holds: the item is as wide as with the widest value it keeps room for.
            const narrow = timed.implicitWidth;
            timed.valueText = "000s";
            compare(timed.implicitWidth, narrow);
            timed.valueText = "5s";
        }

        function test_an_ended_fit_keeps_no_room() {
            const value = findChild(ended, "statusBar.fit.value");
            compare(ended.valueSlot, value.implicitWidth, "Without a fit the item is no wider than its value");
            verify(ended.implicitWidth < timed.implicitWidth, "The same text takes less width once the fit has ended");
            const narrow = ended.implicitWidth;
            ended.valueText = "000s";
            tryVerify(() => ended.implicitWidth > narrow, 1000, "A longer value widens the item");
            ended.valueText = "5s";
            tryCompare(ended, "implicitWidth", narrow, 1000, "A shorter value gives the width back");
        }
    }
}
