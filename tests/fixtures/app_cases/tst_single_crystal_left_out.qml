// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app.test 1.0
import edi.app

// The read-out of a reflection the fit leaves out says why on a single crystal's Pattern tab, as on its Meas vs calc tab.
Item {
    id: root

    width: 900
    height: 700

    SingleCrystalChart {
        id: chart

        anchors.fill: parent
        shown: true
        experiment: Session.project ? Session.project.currentExperiment : null
    }

    TestCase {
        name: "SingleCrystalLeftOut"
        when: windowShown

        function cleanup() {
            Session.closeProject();
        }
        // The read-out's lines at the strongest reflection, whose bar is the highest.
        function strongest() {
            const text = findChild(chart, "chart.hover.text");
            for (let y = 60; y < 300; y += 5)
                for (let x = 60; x < root.width; x += 9) {
                    mouseMove(chart, x, y);
                    if (text.text !== "")
                        return text.text.replace(/<br>/g, "\n").replace(/<[^>]*>/g, "").split("\n");
                }
            return [];
        }
        function test_the_reason() {
            const shown = Preferences.patternHoverShown;
            Preferences.patternHoverShown = true;
            verify(Session.openProject(TestFiles.url(TestFiles.copyFolder(ExampleRoots.fixedUrl("sc-neut-cwl_tb2ti2o7-heidi_exclusions/project")))), Session.lastError);
            tryVerify(() => Session.project.currentExperiment !== null && !Session.project.calculating, 60000);
            wait(800);
            const used = strongest();
            verify(used.length > 0 && !used.join().includes("left out"), used.join());
            Session.project.currentExperiment.toggleExcludedReflection(10, 10, 0);
            tryVerify(() => !Session.project.calculating, 60000);
            wait(800);
            const left = strongest();
            Preferences.patternHoverShown = shown;
            compare(left[0], used[0]);
            compare(left[left.length - 1], "left out of the fit: excluded by its indices");
        }
    }
}
