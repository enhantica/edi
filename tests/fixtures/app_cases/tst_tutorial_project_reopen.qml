// SPDX-License-Identifier: BSD-3-Clause
import QtCore
import QtQuick
import QtTest

import edi.app

TestCase {
    name: "TutorialProjectReopen"
    when: windowShown

    property var window: null

    function initTestCase() {
        const main = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(main.status === Component.Ready, main.errorString());
        window = main.createObject(null);
        window.visible = true;
    }

    function cleanupTestCase() {
        window?.destroy();
    }

    function cleanup() {
        const panel = findChild(window, "tutorialPanel");
        if (panel?.opened) {
            panel.stop();
            tryVerify(() => !panel.opened);
        }
        Session.closeProject();
    }

    function test_reopen_data() {
        return [
            {
                tag: "folder",
                zip: false
            },
            {
                tag: "zip",
                zip: true
            },
            {
                tag: "folder-next",
                zip: false,
                fromNext: true
            },
            {
                tag: "zip-next",
                zip: true,
                fromNext: true
            },
            {
                tag: "outside-folder",
                zip: false,
                outside: true
            }
        ];
    }

    function test_reopen(data) {
        verify(Session.createProject("unsaved-work", ""), Session.lastError);
        const original = Session.project;
        original.title = "Unsaved workspace";
        verify(original.modified);
        verify(Session.createProjectAside("tutorial-project", ""), Session.lastError);
        verify(Session.projectSetAsideModified);
        const name = "tutorial-reopen-" + Date.now() + (data.zip ? ".zip" : "");
        const savePath = StandardPaths.writableLocation(StandardPaths.TempLocation) + "/" + name;
        tryVerify(() => Session.project.readyForEdit());
        verify(Session.saveProjectAs(savePath, data.zip, false), Session.lastError);
        if (data.outside)
            verify(Session.createProject("tutorial-placeholder", ""), Session.lastError);

        const panel = findChild(window, "tutorialPanel");
        verify(panel);
        const kind = data.zip ? "zip" : "folder";
        const open = (data.outside ? "opened-local:" : "opened:") + name;
        panel.begin({
            id: "test-project-reopen",
            title: "Reopen a project",
            completion: [],
            steps: [
                {
                    title: "Open the saved project",
                    text: "Open the saved project.",
                    page: "project",
                    target: "project.load." + kind,
                    check: open
                },
                {
                    title: "Check the project",
                    text: "Check the project location.",
                    page: "project",
                    target: "project.location"
                }
            ]
        }, true);
        tryVerify(() => panel.opened);
        verify(!panel.holds(open));
        const generation = Session.projectGeneration();
        const run = panel.run;
        if (data.outside) {
            panel.next();
            compare(Session.projectGeneration(), generation);
            compare(panel.step, 0);
            verify(!panel.holds(open));
        }

        if (data.fromNext) {
            panel.next();
        } else {
            AppState.openProjectRequested(data.zip);
            const chooser = findChild(window, data.zip ? "project.openZipChooser" : "project.openFolderChooser");
            verify(chooser);
            tryVerify(() => chooser.visible);
            compare(chooser.tutorialRun, run);
            compare(panel.run, run);
            verify(Session.projectSetAsideModified);
            chooser.close();
            window.openChosenProject(savePath, run, data.zip);
        }
        tryVerify(() => Session.projectGeneration() > generation);
        if (!data.fromNext)
            verify(panel.holds(open));
        tryCompare(panel, "step", 1);
        compare(panel.projectAtName(name), Session.projectLocation);
        panel.stop();
        tryVerify(() => !panel.opened);
        compare(Session.project, original);
        compare(original.title, "Unsaved workspace");
        verify(original.modified);
    }
}
