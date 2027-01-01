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
        const name = "tutorial-reopen-" + Date.now() + (data.zip ? ".zip" : "");
        const folder = StandardPaths.writableLocation(StandardPaths.TempLocation);
        const savePath = folder + "/" + name;
        const otherFolder = folder + "/" + name + "-other";
        const otherPath = otherFolder + "/" + name;
        if (!data.outside) {
            verify(Session.createProject("other-project", ""), Session.lastError);
            tryVerify(() => Session.project.readyForEdit());
            verify(Session.saveProjectAs(otherFolder, false, false), Session.lastError);
            tryVerify(() => Session.project.readyForEdit());
            verify(Session.saveProjectAs(otherPath, data.zip, false), Session.lastError);
            Session.closeProject();
        }
        verify(Session.createProject("unsaved-work", ""), Session.lastError);
        const original = Session.project;
        original.title = "Unsaved workspace";
        verify(original.modified);
        verify(Session.createProjectAside("tutorial-project", ""), Session.lastError);
        verify(Session.projectSetAsideModified);
        if (data.outside) {
            tryVerify(() => Session.project.readyForEdit());
            verify(Session.saveProjectAs(savePath, data.zip, false), Session.lastError);
            verify(Session.createProject("tutorial-placeholder", ""), Session.lastError);
        }

        const panel = findChild(window, "tutorialPanel");
        verify(panel);
        const kind = data.zip ? "zip" : "folder";
        const open = (data.outside ? "opened-local:" : "opened:") + name;
        const save = {
            title: "Save the project",
            text: "Save the project.",
            page: "project",
            target: "project.saveAs",
            check: "saved-as:" + name
        };
        panel.begin({
            id: "test-project-reopen",
            title: "Reopen a project",
            completion: [],
            steps: [...(data.outside ? [] : [save]),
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
        // What comes true before the first card stands is not the user's.
        tryVerify(() => panel.opened && !panel.settling);
        if (!data.outside) {
            tryVerify(() => Session.project.readyForEdit());
            verify(Session.saveProjectAs(savePath, data.zip, false), Session.lastError);
            tryCompare(panel, "step", 1);
            tryVerify(() => !panel.settling);
        }
        verify(!panel.holds(open));
        const generation = Session.projectGeneration();
        if (data.outside) {
            panel.next();
            compare(Session.projectGeneration(), generation);
            compare(panel.step, 0);
            verify(!panel.holds(open));
        } else {
            choose(panel, kind, otherPath);
            tryVerify(() => Session.projectGeneration() > generation);
            verify(Session.openedProjectLocation().endsWith(name + "-other/" + name));
            verify(!panel.holds(open));
            compare(panel.step, 1);
        }

        const beforeReopen = Session.projectGeneration();
        if (data.fromNext) {
            panel.next();
        } else {
            choose(panel, kind, savePath);
        }
        tryVerify(() => Session.projectGeneration() > beforeReopen);
        tryCompare(panel, "step", data.outside ? 1 : 2);
        if (data.outside)
            verify(Session.openedProjectLocation().endsWith("/" + name));
        else
            compare(Session.openedProjectLocation(), panel.savedProjects[name].path);
        panel.stop();
        tryVerify(() => !panel.opened);
        compare(Session.project, original);
        compare(original.title, "Unsaved workspace");
        verify(original.modified);
    }

    function choose(panel, kind, path) {
        const run = panel.run;
        const zip = kind === "zip";
        AppState.openProjectRequested(zip);
        const chooser = findChild(window, zip ? "project.openZipChooser" : "project.openFolderChooser");
        verify(chooser);
        tryVerify(() => chooser.visible);
        compare(chooser.tutorialRun, run);
        compare(panel.run, run);
        verify(Session.projectSetAsideModified);
        chooser.close();
        window.openChosenProject(path, run, zip);
    }
}
