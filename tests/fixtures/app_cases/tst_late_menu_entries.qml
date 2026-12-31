// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// A menu made in the background, as a page's menus are, gets its entries after itself. At its first opening every one
// of them is among what a screen reader is told, not only those that had room in the still empty menu.
TestCase {
    id: test

    name: "LateMenuEntries"
    when: windowShown
    width: 800
    height: 600

    Component {
        id: made

        LoadFileMenu {
            namePrefix: "probe.data"
        }
    }

    function entries(menu): var {
        return Array.from({
            "length": menu.count
        }, (_, index) => menu.itemAt(index));
    }

    function test_every_entry_is_told_at_the_first_opening() {
        const making = made.incubateObject(test, {}, Qt.Asynchronous);
        tryVerify(() => making.status === Component.Ready);
        const menu = making.object;
        tryCompare(menu, "count", 5);
        // The closed menu has taken in what came late.
        wait(50);
        menu.popup(test, 0, 0);
        compare(entries(menu).filter(entry => entry.Accessible.ignored).map(entry => entry.text), []);
        tryCompare(menu, "opened", true);
        const tops = entries(menu).map(entry => entry.y);
        verify(tops.every((top, index) => index === 0 || tops[index - 1] < top), `Each entry stands below the one before it: ${tops}`);
        menu.close();
        tryCompare(menu, "visible", false);
        menu.destroy();
    }
}
