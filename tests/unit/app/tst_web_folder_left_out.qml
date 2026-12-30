// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import "ExampleProjects.js" as FixedExamples
import QtQuick.Controls
import QtTest

import edi.app
import edi.app.test

// The files a web folder lists are what its page names; Load N datasets as says how many of them are not among the N.
Item {
    id: root

    width: 1000
    height: 800

    TestWebServer {
        id: host
    }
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
        name: "WebFolderLeftOut"
        when: windowShown

        readonly property string pattern: "20 10 1\n30 12 1\n40 11 1\n"

        function initTestCase() {
            verify(FixedExamples.fixture(Session, "pd-neut-cwl_lbco-hrpt"), "The example opens");
            tryVerify(() => !Session.project.calculating, 30000, "The example is calculated");
            page.active = true;
        }
        function dialog(name) {
            let found = null;
            tryVerify(() => {
                found = findChild(root.Overlay.overlay, name);
                return found !== null && found.opened;
            }, 15000, "The dialog opens");
            return found;
        }

        function test_count_data() {
            return [
                {
                    tag: "names",
                    names: ["a.xye", "b.xye", "scan 030K.xye", "scan (1).xye", "read me.pdf"],
                    taken: 2,
                    left: "2 files were left out, see Messages",
                    messages: 1
                },
                {
                    tag: "name and content",
                    names: ["a.xye", "b.xye", "c.xye", "scan 030K.xye"],
                    unreadable: ["notes.dat", "log.xye"],
                    taken: 3,
                    left: "3 files were left out, see Messages",
                    messages: 2
                },
                {
                    tag: "one",
                    names: ["a.xye", "b.xye", "c+d.xye"],
                    taken: 2,
                    left: "1 file was left out, see Messages",
                    messages: 1
                },
                // After loads that left files out.
                {
                    tag: "none",
                    names: ["a.xye", "b.xye", "readme.pdf"],
                    taken: 2,
                    left: "",
                    messages: 0
                }
            ];
        }
        function test_count(data) {
            const folder = `/${data.tag.replace(/ /g, "")}/`;
            for (const name of data.names)
                host.serveText(folder + name, pattern);
            for (const name of data.unreadable ?? [])
                host.serveText(folder + name, "written by hand\n");
            said.clear();
            const address = findChild(page.item, "webAddress") ?? findChild(root.Overlay.overlay, "webAddress");
            verify(address !== null, "The page has the web address dialog");
            address.openFor("data", Session.project.currentExperiment);
            findChild(address.contentItem, "webAddress.address").text = host.url(folder);
            address.load();

            // Closed before it is judged, so a wrong one does not stand in the next case's way.
            const choice = dialog("datasets.choice");
            const line = findChild(choice.contentItem, "datasets.leftOut");
            const shown = [choice.title, line !== null && line.visible ? line.text : "", said.count];
            choice.reject();
            tryVerify(() => findChild(root.Overlay.overlay, "datasets.choice") === null, 5000, "The dialog closes");
            compare(shown, [`Load ${data.taken} datasets as`, data.left, data.messages], "The dialog counts the files left out, and Messages tells of them");
        }
    }
}
