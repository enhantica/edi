// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

TestCase {
    name: "TutorialWaitState"
    when: windowShown

    property var window: null
    property var panel: null

    Component {
        id: chooserMarker

        Item {
            objectName: "test.tutorialChooser"
            width: 18
            height: 18
        }
    }

    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        window.visible = true;
        panel = findChild(window, "tutorialPanel");
        verify(panel);
    }

    function cleanupTestCase() {
        window?.destroy();
    }

    function cleanup() {
        panel.stop();
        tryVerify(() => !panel.opened);
    }

    function beginLesson(check) {
        panel.begin({
            id: "fixture-wait-state",
            title: "Test save and reopen",
            steps: [
                {
                    page: "home",
                    target: "",
                    files: false,
                    text: "Read this note."
                },
                {
                    page: "home",
                    target: "",
                    files: false,
                    text: "Record the present state.",
                    check: check
                },
                {
                    page: "home",
                    target: "",
                    files: false,
                    text: "Continue the lesson."
                }
            ]
        }, false);
        tryVerify(() => panel.opened);
        panel.forward();
        compare(panel.step, 1);
    }

    function stagingRequest(request) {
        return {
            request: request,
            run: panel.run,
            step: panel.step,
            project: Session.project,
            check: ""
        };
    }

    function test_stale_staging_cannot_publish_or_clear_current_request() {
        beginLesson("");
        const oldRun = stagingRequest(100);
        panel.afterStaging = oldRun;
        panel.stop();
        tryVerify(() => !panel.opened);
        beginLesson("");
        const live = stagingRequest(101);
        compare(live.step, oldRun.step);
        verify(live.run !== oldRun.run);
        panel.afterStaging = live;
        Session.tutorialFilesStaged(oldRun.request, "file:///discarded");
        compare(panel.afterStaging.request, live.request);
        compare(panel.stagedFolder, "");

        panel.back();
        compare(panel.afterStaging, null);
        panel.forward();
        compare(panel.step, live.step);
        Session.tutorialFilesStaged(live.request, "file:///discarded");
        compare(panel.stagedFolder, "");

        // A delivered callback with the original request record must still check its run.
        panel.afterStaging = oldRun;
        Session.tutorialFilesStaged(oldRun.request, "file:///discarded");
        compare(panel.stagedFolder, "");

        const current = stagingRequest(102);
        panel.afterStaging = current;
        Session.tutorialFilesStaged(current.request, "file:///current");
        compare(panel.afterStaging, null);
        compare(panel.stagedFolder, "file:///current");
    }

    function test_wait_explains_the_next_unsatisfied_check_and_clears_on_back() {
        const marker = chooserMarker.createObject(window.contentItem);
        beginLesson("menu-closed:test.tutorialChooser;files-saved");
        verify(!panel.waiting);
        panel.waitStep = panel.step;
        panel.updateWait();
        compare(panel.waitText, panel.waitReason("menu-closed:test.tutorialChooser"));
        marker.visible = false;
        tryCompare(panel, "waitText", panel.waitReason("files-saved"));

        panel.back();
        panel.forward();
        compare(panel.step, 1);
        compare(panel.waitText, "");
        verify(!panel.waiting);
        marker.destroy();
    }
}
