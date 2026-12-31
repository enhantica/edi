// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtTest

import EasyApplication.Gui.Globals as EaGlobals
import edi.app
import edi.app.test

// Reset clears the scan's fits after its question. Then nothing is left to clear, and the focus the question gives back
// stays neither on the unavailable button nor on Fit, which a second press would start; Tab goes on to Fit. Follow
// gives its focus up the same way when the scan ends.
Item {
    id: root

    width: 1400
    height: 700

    // The window has other buttons before and after the bar, as the app has.
    Button {
        id: before

        y: 100
        text: "before"
    }
    StatusBar {
        id: bar

        width: root.width
    }
    Button {
        id: after

        y: 200
        text: "after"
    }

    TestCase {
        name: "ResetPassesFocus"
        when: windowShown

        function cleanup() {
            Session.closeProject();
            EaGlobals.Vars.appBarCurrentIndex = 0;
        }
        function open() {
            const folder = TestFiles.copyFolder(ApplicationInfo.localPath(ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20_scan-3f/project")));
            verify(Session.openProject(TestFiles.url(folder)), Session.lastError);
            tryVerify(() => Session.project.currentExperiment !== null && !Session.project.calculating, 60000);
            EaGlobals.Vars.appBarCurrentIndex = 4;
        }
        // Follow can do nothing once the scan has ended.
        function test_follow_after_the_scan() {
            open();
            const fit = Session.project.fit, follow = findChild(bar, "statusBar.fit.follow");
            fit.start();
            tryVerify(() => follow.clickable, 60000);
            follow.forceActiveFocus(Qt.TabFocusReason);
            verify(follow.activeFocus);
            tryVerify(() => !fit.running && !follow.clickable, 60000);
            wait(300);
            compare(root.Window.activeFocusItem.objectName, "statusBar.fit.buttons");
            keyClick(Qt.Key_Space);
            verify(!fit.running);
            // Reset is the first button of the row, and there is something to clear now.
            verify(fit.canReset);
            keyClick(Qt.Key_Tab);
            compare(root.Window.activeFocusItem.objectName, "statusBar.fit.reset");
        }
        function test_after_the_question_data() {
            return [
                {tag: "keyboard", mouse: false},
                {tag: "mouse", mouse: true}
            ];
        }
        function test_after_the_question(row) {
            open();
            const fit = Session.project.fit, reset = findChild(bar, "statusBar.fit.reset");
            tryVerify(() => reset.visible);
            if (!fit.canReset) {
                fit.start();
                tryVerify(() => !fit.running && fit.canReset, 60000);
            }
            const focused = () => root.Window.activeFocusItem?.objectName ?? "";
            if (row.mouse) {
                mouseClick(reset);
            } else {
                reset.forceActiveFocus(Qt.TabFocusReason);
                keyClick(Qt.Key_Space);
            }
            tryVerify(() => focused() === "statusBar.fit.resetDialog.ok", 5000);
            if (row.mouse)
                mouseClick(root.Window.activeFocusItem);
            else
                keyClick(Qt.Key_Space);
            tryVerify(() => !fit.canReset, 10000);
            wait(500);
            verify(!focused().startsWith("statusBar.fit.reset") && focused() !== "statusBar.fit.button", focused());
            // Pressed once more, the keys start no fit.
            for (const key of [Qt.Key_Space, Qt.Key_Return, Qt.Key_Enter])
                keyClick(key);
            wait(200);
            verify(!fit.running && !fit.canReset);
            keyPress(Qt.Key_Space);
            wait(600);
            keyRelease(Qt.Key_Space);
            verify(!fit.running);
            const place = root.Window.activeFocusItem;
            keyClick(Qt.Key_Tab);
            compare(focused(), "statusBar.fit.button");
            place.forceActiveFocus();
            keyClick(Qt.Key_Backtab, Qt.ShiftModifier);
            verify(before.activeFocus, String(root.Window.activeFocusItem));
        }
    }
}
