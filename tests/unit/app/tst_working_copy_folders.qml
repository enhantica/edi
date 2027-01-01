// live_examples: The live release example must open as a disposable working copy.
// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import edi.app.test 1.0

// A project of the examples folder opens from a working copy in a temporary folder. That folder stays as long as an
// open project, or one set aside, works in it, and goes once its project is closed. The examples folder stays.
TestCase {
    name: "WorkingCopyFolders"

    property string readOnlySource: ""

    function cleanup() {
        if (Session.hasProjectSetAside)
            Session.restoreProjectSetAside();
        Session.closeProject();
        if (readOnlySource !== "")
            verify(TestFiles.setWritable(readOnlySource, true), "The fixed scratch source can be removed");
        readOnlySource = "";
    }
    function openCopyOf(source) {
        verify(Session.openProject(source), "The example opens: " + Session.lastError);
        const place = Session.project.path;
        verify(place !== SettingsProof.localPath(source), "The project works in a copy");
        verify(Session.needsSaveAs, "The copy is not a place of the user's own");
        verify(Session.projectDirectoryExists(place), "The copy is on the disk");
        return place;
    }

    function test_a_copy_goes_with_its_project_data() {
        return [
            {tag: "one-dataset", folder: ExampleRoots.fixed("pd-neut-cwl_lbco-hrpt/project")},
            {tag: "scan", folder: ExampleRoots.fixed("pd-neut-cwl_cosio-d20_scan-3f/project")},
            {tag: "published-example", folder: ExampleRoots.liveCli("pd-neut-cwl_lbco-hrpt/project"), live: true}
        ];
    }
    function test_a_copy_goes_with_its_project(data) {
        let source = Probe.repoUrl(data.folder);
        if (!data.live) {
            readOnlySource = TestFiles.copyFolder(Qt.resolvedUrl("../../../" + data.folder));
            verify(readOnlySource !== "" && TestFiles.setWritable(readOnlySource, false),
                   "The fixed regression project is copied to a read-only source");
            source = TestFiles.url(readOnlySource);
        }
        const first = openCopyOf(source);
        verify(Session.setProjectAside(), Session.lastError);
        verify(!Session.hasProject);
        verify(Session.projectDirectoryExists(first), "The project set aside keeps its copy");

        const second = openCopyOf(source);
        verify(second !== first, "Each opening makes a copy of its own");
        verify(Session.projectDirectoryExists(first), "Another project leaves the copy of the one set aside");

        verify(Session.restoreProjectSetAside(), Session.lastError);
        compare(Session.project.path, first);
        tryVerify(() => !Session.projectDirectoryExists(second), 10000, "The copy of the closed project is removed");
        verify(Session.projectDirectoryExists(first), "The project that is open again keeps its copy");

        Session.closeProject();
        verify(!Session.hasProject);
        tryVerify(() => !Session.projectDirectoryExists(first), 10000, "The last copy is removed too");
        verify(Session.projectDirectoryExists(SettingsProof.localPath(source)),
               "The example itself stays");
    }
}
