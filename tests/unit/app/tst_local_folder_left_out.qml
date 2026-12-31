// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import "ExampleProjects.js" as FixedExamples
import QtQuick.Controls
import QtTest

import edi.app
import edi.app.test

// Load N datasets as says how many files of a folder on this computer are not among the N, as it does for a web folder.
Item {
    id: root

    width: 1000
    height: 800

    Loader {
        id: page
        active: false
        sourceComponent: ExperimentsGroup {
            width: 800
            project: Session.project
            collapsed: false
            pageShown: true
        }
    }
    SignalSpy {
        id: said
        target: Session.project
        signalName: "message"
    }

    TestCase {
        name: "LocalFolderLeftOut"
        when: windowShown

        readonly property string pattern: "20 10 1\n30 12 1\n40 11 1\n"

        function initTestCase() {
            verify(FixedExamples.fixture(Session, "pd-neut-cwl_lbco-hrpt"), "The example opens");
            tryVerify(() => !Session.project.calculating, 30000, "The example is calculated");
            page.active = true;
        }

        function test_count_data() {
            return [
                {
                    tag: "two",
                    unreadable: ["empty.xye", "notes.dat"],
                    left: "2 files were left out, see Messages"
                },
                {
                    tag: "one",
                    unreadable: ["log.xye"],
                    left: "1 file was left out, see Messages"
                },
                // After loads that left files out. Any name loads from this computer.
                {
                    tag: "none",
                    unreadable: [],
                    left: ""
                }
            ];
        }
        function test_count(data) {
            const folder = TestFiles.copyFolder(ExampleRoots.fixedUrl("pd-neut-cwl_lbco-hrpt/project/structures")) + "/runs";
            for (const name of ["a.xye", "scan 030K.xye", "scan (1)+é.xye"])
                verify(TestFiles.writeText(`${folder}/${name}`, pattern), "The data file is written");
            verify(TestFiles.writeText(`${folder}/read me.pdf`, "no measurement"), "The other file is written");
            for (const name of data.unreadable)
                verify(TestFiles.writeText(`${folder}/${name}`, "written by hand\n"), "The unreadable file is written");
            said.clear();
            Session.project.listDatasetFolder(Session.project.currentExperiment, TestFiles.url(folder));

            let choice = null;
            tryVerify(() => {
                choice = findChild(root.Overlay.overlay, "datasets.choice");
                return choice !== null && choice.opened;
            }, 15000, "The dialog opens");
            // Closed before it is judged, so a wrong one does not stand in the next case's way.
            const line = findChild(choice.contentItem, "datasets.leftOut");
            const shown = [choice.title, line !== null && line.visible ? line.text : "", said.count];
            choice.reject();
            tryVerify(() => findChild(root.Overlay.overlay, "datasets.choice") === null, 5000, "The dialog closes");
            compare(shown, ["Load 3 datasets as", data.left, data.unreadable.length > 0 ? 1 : 0], "The dialog counts the files left out, and one message tells of them");
            for (const name of data.unreadable)
                verify(said.signalArguments[0][0].includes(name), "The message names each file left out");
        }
    }
}
