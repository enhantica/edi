// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtTest

import edi.app
import edi.app.test

// The remove button of a Recent projects row (edi ADR-0052): what the browser would delete for good is asked about
// first, a row that only names a place on the disk goes at once. The rows are the web app's by their paths; the list
// they are removed from is the desktop's.
Item {
    id: root

    width: 700
    height: 700

    RecentProjectsGroup {
        id: recent

        width: 600
        collapsed: false
    }

    TestCase {
        name: "RecentProjectRemoval"
        when: windowShown

        readonly property list<string> listed: ["place:stored", "place:disk", "place:edited", "kept:edited", "/data/lif"]
        property var before: []

        function initTestCase() {
            before = Array.from(RecentProjects.settings.recent);
        }
        function cleanupTestCase() {
            RecentProjects.settings.recent = before;
        }
        function init() {
            show(listed);
        }
        function cleanup() {
            const dialog = question();
            if (dialog !== null)
                dialog.reject();
            tryVerify(() => question() === null, 5000, "The question closes");
        }
        function show(paths) {
            RecentProjects.settings.recent = paths;
            compare(shown(), paths, "The table lists the projects");
            for (let i = 0; i < paths.length; ++i)
                RecentProjects.rows.setProperty(i, "inBrowser", paths[i] === "place:stored");
        }
        function shown() {
            const paths = [];
            for (let i = 0; i < RecentProjects.rows.count; ++i)
                paths.push(RecentProjects.rows.get(i).path);
            return paths;
        }
        function question() {
            for (const item of root.Overlay.overlay.children) {
                const marker = findChild(item, "tutorial.dialogOwner");
                if (marker !== null && marker.owner.objectName === "recentProjects.forget")
                    return marker.owner;
            }
            return null;
        }
        function remove(path) {
            const name = `recentProjects.remove.${listed.indexOf(path)}`;
            tryVerify(() => findChild(recent, name) !== null, 5000, "the row has its button");
            waitForRendering(recent);
            mouseClick(findChild(recent, name));
        }

        function test_only_the_row_goes_data() {
            return [
                {
                    tag: "project on the disk",
                    path: "place:disk"
                },
                {
                    tag: "desktop folder",
                    path: "/data/lif"
                }
            ];
        }
        function test_only_the_row_goes(row) {
            remove(row.path);
            compare(shown(), listed.filter(path => path !== row.path), "Only that row goes");
            compare(question(), null, "nothing is asked");
        }

        function test_asked_first_data() {
            return [
                {
                    tag: "stored in the browser",
                    path: "place:stored",
                    title: "Delete project?",
                    text: "The project place:stored will be deleted from this browser."
                },
                {
                    tag: "on the disk with kept changes",
                    path: "place:edited",
                    title: "Delete unsaved changes?",
                    text: "The unsaved changes kept for place:edited will be deleted. Its files on this computer stay."
                },
                {
                    tag: "kept changes",
                    path: "kept:edited",
                    title: "Delete unsaved changes?",
                    text: "The unsaved changes kept for kept:edited will be deleted."
                }
            ];
        }
        function test_asked_first(row) {
            remove(row.path);
            compare(shown(), listed, "nothing goes before the answer");
            tryVerify(() => question() !== null && question().opened, 5000, "The question opens");
            compare(question().title, row.title, "The title says what is deleted");
            compare(question().consequence, row.text, "The question says what is lost");
            mouseClick(question().standardButton(Dialog.Cancel));
            tryVerify(() => question() === null, 5000, "Cancel closes the question");
            compare(shown(), listed, "Cancel keeps it");

            remove(row.path);
            tryVerify(() => question() !== null && question().opened, 5000, "The question opens again");
            mouseClick(question().standardButton(Dialog.Ok));
            compare(shown(), listed.filter(path => path !== row.path), "OK removes that row alone");
        }

        // The list can change while the question is open, as when a save in another place lists it first.
        function test_answer_follows_the_project() {
            remove("place:stored");
            tryVerify(() => question() !== null && question().opened, 5000, "The question opens");
            show(["place:new"].concat(listed));
            mouseClick(question().standardButton(Dialog.Ok));
            compare(shown(), ["place:new"].concat(listed.slice(1)), "The project asked about goes, wherever its row is now");
        }
    }
}
