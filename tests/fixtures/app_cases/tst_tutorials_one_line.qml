// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// Every entry of the Tutorials list fits its description on one line at the dialog's width, measured with the font
// the list draws it in (the owner, 2026-12-02): the dialog is 45 em wide at most and its descriptions do not wrap.
TestCase {
    name: "TutorialsOneLine"
    when: windowShown

    property var window: null

    function initTestCase() {
        failOnWarning(/qml|QML|\.js:/);
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        verify(window);
        window.visible = true;
    }
    function cleanupTestCase() {
        window.destroy();
    }

    function test_every_description_fits_one_line_data() {
        return [
            {
                tag: "1440x900",
                width: 1440,
                height: 900
            },
            {
                tag: "1024x700",
                width: 1024,
                height: 700
            }
        ];
    }

    function test_every_description_fits_one_line(size) {
        window.width = size.width;
        window.height = size.height;
        AppState.open(AppState.Page.Home);
        // The dialog measures its list against the window as it opens, so the new size has to have arrived.
        tryCompare(window.contentItem, "height", size.height, 3000, "the window takes its new height");
        const dialog = findChild(window, "tutorials");
        dialog.open();
        tryVerify(() => dialog.opened, 3000, "the Tutorials dialog opens");
        verify(dialog.contentWidth <= dialog.widthCap + 0.5, "the dialog keeps to its cap");
        verify(dialog.widthCap <= 45 * dialog.cellMargins / 2.5 + 0.5, "the cap is at most 45 em");
        const room = dialog.contentWidth - dialog.cellMargins;
        const long = dialog.tutorials.filter(tutorial => dialog.textWidth(tutorial.description) > room);
        compare(long.map(tutorial => tutorial.id).join(", "), "", "descriptions wider than one line");
        verify(!dialog.wraps, `the list draws its descriptions on one line (measured ${dialog.longestDetail}, room ${room})`);
        verify(dialog.height <= window.height, "the dialog fits vertically");
        dialog.close();
        tryVerify(() => !dialog.visible, 3000);
    }
}
