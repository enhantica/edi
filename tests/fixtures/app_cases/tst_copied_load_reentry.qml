// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app
import edi.app.test

// A copied scan's folder belongs to its own load (ADR-0126). Another load refused while the first one's edit is being
// published, here one started by a notification of that publication, does not remove it: the first load settles as
// loaded and the project keeps every copied file.
TestCase {
    id: test

    name: "CopiedLoadReentry"
    when: windowShown

    readonly property url lbco: FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt")
    readonly property string d20: "../../../" + ExampleRoots.fixed("pd-neut-cwl_cosio-d20_scan-3f/project/experiments/d20_scan/")
    readonly property var files: ["all594687.dat", "all594791.dat", "all594842.dat"].map(name => Qt.resolvedUrl(d20 + name))

    property bool armed: false
    property bool nestedStarted: false
    property string nestedRefusal: ""
    property var settled: ({})

    Connections {
        target: Session.project
        function onExperimentModelsChanged() {
            if (!test.armed) return;
            test.armed = false;
            // A load the first publication's notification starts; a file that is not local is refused at once.
            test.nestedStarted = Session.project.loadDatasets(Session.project.currentExperiment,
                                                              ["https://example.invalid/scan.dat"], true);
            test.nestedRefusal = Session.project.lastError;
        }
        function onDataLoadSettled(load, loaded) {
            const next = Object.assign({}, test.settled);
            next[load] = loaded;
            test.settled = next;
        }
    }

    function cleanup() {
        armed = false;
        Session.closeProject();
    }

    function test_a_refused_load_during_the_publication_keeps_the_copy() {
        verify(Session.openProject(lbco), Session.lastError);
        Session.project.askDataLoadOptions = false;
        armed = true;
        verify(Session.project.loadDatasets(Session.project.currentExperiment, files, true), Session.project.lastError);
        const load = Session.project.startedDataLoad();
        verify(load > 0);
        tryVerify(() => test.settled[load] !== undefined, 60000, "the copied scan settles");

        verify(!armed, "the publication notified, and the second load ran inside it");
        verify(!nestedStarted);
        verify(nestedRefusal.indexOf("not a local file") >= 0, nestedRefusal);
        compare(test.settled[load], true, "the first load is loaded");
        const folder = Session.project.path + "/" + Session.project.analysis.sequentialFit.dataDir;
        compare(TestFiles.fileCount(folder), files.length, folder);
    }
}
