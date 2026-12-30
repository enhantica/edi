// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app
import edi.app.test

// A scan shows each dataset's own background. The project saves the template's, which it leaves as it was: the same mode
// and the same points, whether they are the user's or estimated.
TestCase {
    name: "ScanKeepsTemplateBackground"
    when: windowShown

    readonly property url scan: ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20_scan-3f/project")

    function settle() {
        tryVerify(() => !Session.project.calculating && Session.project.fit.available, 60000,
                  Session.project.fit.unavailableReason);
    }

    // The intensities the Experiment page lists: the shown dataset's own after the scan.
    function shown() {
        const points = Session.project.currentExperiment.background;
        return Array.from({length: points.count}, (_, row) => points.text(row, "intensity"));
    }

    function cleanup() {
        if (Session.project && Session.project.fit.running)
            Session.project.fit.cancel();
        tryVerify(() => !Session.project || !Session.project.fit.running, 60000, "no fit is left running");
        Session.closeProject();
    }

    function test_saved_points_data() {
        return [
            {tag: "sequential, manual", fitting: "sequential", mode: "manual"},
            {tag: "sequential, auto", fitting: "sequential", mode: "auto"},
            {tag: "independent, manual", fitting: "independent", mode: "manual"},
            {tag: "independent, auto", fitting: "independent", mode: "auto"}
        ];
    }

    function test_saved_points(row) {
        const copy = TestFiles.copyFolder(scan);
        const analysis = copy + "/analysis/analysis.edi", experiment = copy + "/experiments/d20.edi";
        const fitting = TestFiles.readText(analysis).replace("_fitting_mode.type sequential", "_fitting_mode.type " + row.fitting);
        verify(TestFiles.writeText(analysis, fitting));
        const background = TestFiles.readText(experiment).replace("_background.type line-segment",
            `_background_estimate.mode ${row.mode}\n_background.type line-segment`);
        verify(background.includes("_background_estimate.mode"));
        verify(TestFiles.writeText(experiment, background));

        verify(Session.openProject(TestFiles.url(copy)), Session.lastError);
        const project = Session.project;
        settle();
        const before = TestProject.savedBackground(project);
        compare(before.mode, row.mode);
        verify(before.points.length > 2);
        const listed = shown();

        project.fit.start();
        tryVerify(() => !project.fit.running && project.experimentGroups.text(0, "fittedCount") === "3", 240000,
                  "the scan fits its three datasets");
        settle();
        if (row.mode === "auto")  // estimated again from each dataset; the manual points are fixed here
            verify(JSON.stringify(shown()) !== JSON.stringify(listed), "the shown dataset has its own background");
        const after = TestProject.savedBackground(project);
        compare(after.mode, before.mode);
        compare(JSON.stringify(after.points), JSON.stringify(before.points), "the saved background is the template's");
    }
}
