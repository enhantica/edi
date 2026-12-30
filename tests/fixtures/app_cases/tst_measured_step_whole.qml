// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app.test 1.0
import EasyApplication.Gui.Style as EaStyle
import edi.app

// Info's Measured data shows the step of uneven data, its smallest and largest value, whole at every sidebar width, its
// fields under one another in even rows where one row would cut it (edi ADR-0103).
Item {
    id: root

    width: 1400
    height: 800

    MeasuredRangeGroup {
        id: group

        width: EaStyle.Sizes.sideBarContentWidth
        experiment: Session.project ? Session.project.currentExperiment : null
    }

    TestCase {
        name: "MeasuredStepWhole"
        when: windowShown

        function cleanup() {
            Session.closeProject();
        }
        function test_the_step_data() {
            return [
                {tag: "uneven", project: "pd-neut-cwl_yap-spodi_3k", step: "0.0500–0.1000", rows: 2},
                {tag: "even", project: "pd-neut-cwl_lbco-hrpt", step: "0.05", rows: 1}
            ];
        }
        function test_the_step(row) {
            verify(Session.openProject(TestFiles.url(TestFiles.copyFolder(ExampleRoots.fixedUrl(`${row.project}/project`)))), Session.lastError);
            tryVerify(() => Session.project.currentExperiment !== null && !Session.project.calculating, 60000);
            const step = findChild(group, "range.step");
            tryCompare(step, "text", row.step);
            verify(step.contentWidth <= step.width - step.leftPadding - step.rightPadding,
                   `${step.contentWidth} in ${step.width - step.leftPadding - step.rightPadding}`);
            const shown = ["minimum", "maximum", "step", "points", "unmeasured"].map(name => findChild(group, "range." + name)).filter(field => field.visible);
            compare(new Set(shown.map(field => field.y)).size, row.rows);
            verify(shown.every(field => field.width === step.width && field.x + field.width <= EaStyle.Sizes.sideBarContentWidth + 1));
        }
    }
}
