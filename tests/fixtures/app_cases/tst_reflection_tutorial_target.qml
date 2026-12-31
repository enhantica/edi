// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app

Item {
    width: 1200
    height: 600

    SingleCrystalTable {
        id: table

        anchors.fill: parent
        experiment: Session.project ? Session.project.currentExperiment : null
    }

    TestCase {
        name: "ReflectionTutorialTarget"
        when: windowShown

        function fitCell(indices) {
            let cell = null;
            tryVerify(() => {
                cell = table.fitCell(indices, true);
                return ItemLocator.shown(cell);
            });
            const row = Number(cell.objectName.split(".").pop());
            const displayed = ["h", "k", "l"].map(role => table.sourceModel.text(row, role)).join(" ");
            compare(displayed, indices);
            return cell;
        }

        function test_sorted_fit_cells_keep_their_miller_indices() {
            const project = "../../../" + ExampleRoots.fixed("sc-neut-cwl_tb2ti2o7-heidi/project");
            verify(Session.openProject(Qt.resolvedUrl(project)), Session.lastError);
            tryVerify(() => !Session.project.calculating);
            const experiment = table.experiment;
            const model = table.sourceModel;
            verify(model);
            verify(!experiment.reflectionExcluded(4, 0, 0));
            verify(!experiment.reflectionExcluded(1, 1, 1));

            model.sortBy("h");
            const first = fitCell("4 0 0").objectName;
            model.sortBy("h");
            const sorted = fitCell("4 0 0");
            verify(sorted.objectName !== first, "reversing the sort must move the target to a different row");
            sorted.clicked();
            tryVerify(() => experiment.reflectionExcluded(4, 0, 0));
            verify(!experiment.reflectionExcluded(1, 1, 1));

            fitCell("1 1 1").clicked();
            tryVerify(() => experiment.reflectionExcluded(1, 1, 1));
            verify(experiment.reflectionExcluded(4, 0, 0));
        }

        function cleanup() {
            Session.closeProject();
        }
    }
}
