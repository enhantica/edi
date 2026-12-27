// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import EasyApplication.Gui.Globals as EaGlobals
import edi.app
import edi.app.test

// Reset clears the scan's fits after its question. Then nothing is left to clear, and the focus the question gives back
// stays neither on the unavailable button nor on Fit, which a second press would start; Tab goes on to Fit.
Item {
    id: root

    width: 1400
    height: 700

    StatusBar {
        id: bar

        width: root.width
    }

    TestCase {
        name: "ResetPassesFocus"
        when: windowShown

        function cleanup() {
            Session.closeProject();
            EaGlobals.Vars.appBarCurrentIndex = 0;
        }
        function test_after_the_question_data() {
            return [
                {tag: "keyboard", mouse: false},
                {tag: "mouse", mouse: true}
            ];
        }
        function test_after_the_question(row) {
            const folder = TestFiles.copyFolder(ApplicationInfo.localPath(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_cosio-d20_scan-3f/project")));
            verify(Session.openProject(TestFiles.url(folder)), Session.lastError);
            tryVerify(() => Session.project.currentExperiment !== null && !Session.project.calculating, 60000);
            EaGlobals.Vars.appBarCurrentIndex = 4;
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
            if (!row.mouse) {
                keyClick(Qt.Key_Tab);
                compare(focused(), "statusBar.fit.button");
            }
        }
    }
}
