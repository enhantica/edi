// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

// While a fit runs the parameter tables read only, and they stay enabled so they scroll and select;
// the edits come back when the fit ends (the owner, 2026-12-11).
Item {
    id: root

    width: 1400
    height: 900

    readonly property url lbco: FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt")

    ParametersGroup {
        id: parameters

        width: 700
        tableViewportHeight: 800
        project: Session.project
    }

    // A table cell as the Experiment and Structure pages use it.
    ParameterCell {
        id: pageCell

        x: 800
        width: 200
        height: 30
    }

    TestCase {
        name: "ParametersReadOnlyWhileFitting"
        when: windowShown

        function freeBox(row) {
            return findChild(parameters, `parameters.free.${row}`);
        }

        function fittableRow() {
            for (let row = 0; row < 200; ++row) {
                const box = freeBox(row);
                if (box === null)
                    return -1;
                if (box.enabled)
                    return row;
            }
            return -1;
        }

        function test_tables_read_only_while_a_fit_runs() {
            verify(Session.openProject(root.lbco), Session.lastError);
            const project = Session.project;
            tryVerify(() => !project.calculating, 60000);
            tryVerify(() => project.fit.available, 30000);
            tryVerify(() => fittableRow() >= 0, 10000);
            const row = fittableRow();
            const valueCell = findChild(parameters, `parameters.value.${row}`);
            verify(valueCell !== null);
            pageCell.item = valueCell.item;
            verify(!valueCell.editsLocked);
            verify(!pageCell.editsLocked);

            project.fit.start();
            // Checked before the event loop runs again, while the fit is running.
            verify(project.fit.running);
            verify(parameters.enabled, "the table stays enabled, so it scrolls and selects");
            verify(!freeBox(row).enabled, "no Free toggle while the fit runs");
            verify(valueCell.editsLocked, "the Analysis cell's popup does not edit");
            verify(pageCell.editsLocked, "a page's cell does not edit either");
            verify(!valueCell.activeFocusOnTab, "the cell takes no typing");

            tryVerify(() => !project.fit.running, 120000);
            tryVerify(() => freeBox(fittableRow()) !== null && fittableRow() >= 0, 10000);
            verify(!valueCell.editsLocked);
            verify(!pageCell.editsLocked);
        }
    }
}
