// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app

// The read-out of a point near the top of the plot stands below the point, never over the toolbar, whose controls would
// show through its first line.
Item {
    id: root

    width: 1000
    height: 700

    PatternChart {
        id: pattern

        anchors.fill: parent
        shown: visible
        visible: false
        experiment: Session.project ? Session.project.currentExperiment : null
    }
    SingleCrystalChart {
        id: crystal

        anchors.fill: parent
        shown: visible
        visible: false
        comparison: true
        experiment: Session.project ? Session.project.currentExperiment : null
    }

    TestCase {
        name: "HoverBelowToolbar"
        when: windowShown

        function cleanup() {
            pattern.visible = crystal.visible = false;
            Session.closeProject();
        }
        function open(name, chart) {
            verify(Session.openProject(ExampleRoots.fixedUrl(`${name}/project`)), Session.lastError);
            tryVerify(() => Session.project.currentExperiment !== null && !Session.project.calculating, 60000);
            chart.visible = true;
            wait(800);
        }
        function bottomOf(chart, name) {
            const toolbar = findChild(chart, name);
            verify(toolbar !== null && toolbar.visible);
            return toolbar.mapToItem(chart, 0, toolbar.height).y;
        }
        function test_a_pattern() {
            open("pd-neut-cwl_lbco-hrpt", pattern);
            const hover = findChild(pattern, "chart.hover"), bottom = bottomOf(pattern, "chart.toolbar");
            hover.show("x<br>meas<br>calc", 300, bottom + 50);
            verify(hover.y >= bottom, `${hover.y} above ${bottom}`);
            verify(hover.y > bottom + 50);
            // Lower down there is room above the point.
            hover.show("x<br>meas<br>calc", 300, bottom + 200);
            verify(hover.y + hover.height < bottom + 200);
            hover.show("", 0, 0);
        }
        function test_a_single_crystal() {
            const shown = Preferences.patternHoverShown;
            Preferences.patternHoverShown = true;
            open("sc-neut-cwl_tb2ti2o7-heidi", crystal);
            const hover = findChild(crystal, "singleCrystal.hover"), bottom = bottomOf(crystal, "singleCrystal.toolbar");
            // The highest reflection.
            for (let y = bottom + 2; y < root.height - 200 && !hover.visible; y += 5)
                for (let x = 60; x < root.width && !hover.visible; x += 6)
                    mouseMove(crystal, x, y);
            Preferences.patternHoverShown = shown;
            verify(hover.visible);
            verify(hover.y >= bottom, `${hover.y} above ${bottom}`);
        }
    }
}
