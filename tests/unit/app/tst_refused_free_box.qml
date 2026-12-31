// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app
import edi.app.test

// A click on Free that the project refuses changes nothing, so the box shows the parameter's flag again: in the
// parameter table and in a value's popup. A scan dataset that cannot be read refuses every edit while it is chosen.
Item {
    id: root

    width: 1400
    height: 900

    readonly property url scan: ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20_scan-3f/project")

    ParametersGroup {
        id: parameters

        width: 700
        tableViewportHeight: 800
        project: Session.project
    }

    // A table cell as the Structure and Experiment pages use it.
    ParameterCell {
        id: pageCell

        objectName: "pageCell"
        x: 800
        width: 200
        height: 30
    }

    TestCase {
        name: "RefusedFreeBox"
        when: windowShown

        function freeBox(row) {
            return findChild(parameters, `parameters.free.${row}`);
        }

        // The first row whose box can be clicked and is ticked, or is not.
        function rowWith(free) {
            for (let row = 0; freeBox(row) !== null; ++row)
                if (freeBox(row).enabled && freeBox(row).checked === free)
                    return row;
            return -1;
        }

        function cleanup() {
            if (pageCell.contextMenu)
                pageCell.contextMenu.close();
            pageCell.item = null;
            Session.closeProject();
        }

        // The scan with a second data file that holds no numbers.
        function openScan() {
            const copy = TestFiles.copyFolder(root.scan);
            verify(TestFiles.writeText(copy + "/experiments/d20_scan/all594791.dat", "not a\ndata file\n"), "The unreadable file is written");
            verify(Session.openProject(TestFiles.url(copy)), "The scan opens");
            tryVerify(() => !Session.project.calculating && Session.project.fit.available, 30000, "The scan is ready");
            tryVerify(() => rowWith(true) >= 0 && rowWith(false) >= 0, 10000, "The table has a free and a fixed parameter");
        }

        function chooseUnreadable() {
            Session.project.currentExperimentIndex = 1;
            tryCompare(Session.project, "currentDatasetIndex", 1, 5000, "The unreadable dataset is chosen");
            tryVerify(() => !Session.project.calculating, 30000, "The choice is settled");
        }

        function test_table_box_data() {
            return [
                {
                    tag: "free",
                    free: true
                },
                {
                    tag: "fixed",
                    free: false
                }
            ];
        }

        function test_table_box(data) {
            openScan();
            const row = rowWith(data.free);
            const item = findChild(parameters, `parameters.value.${row}`).item;

            chooseUnreadable();
            verify(freeBox(row).enabled, "The box can be clicked");
            mouseClick(freeBox(row));
            verify(item.lastError !== "", "the click is refused");
            compare(item.free, data.free, "The refused click changes no flag");
            compare(freeBox(row).checked, data.free, "the box shows the flag the parameter holds");

            // With a readable dataset again the same click is accepted, and the box still follows the parameter.
            Session.project.currentExperimentIndex = 0;
            tryCompare(Session.project, "currentDatasetIndex", 0, 5000, "The readable dataset is chosen");
            tryVerify(() => !Session.project.calculating, 30000, "The choice is settled");
            mouseClick(freeBox(row));
            compare(item.lastError, "", "The click is accepted");
            compare(item.free, !data.free, "The click changes the flag");
            compare(freeBox(row).checked, !data.free, "The box shows the new flag");
            item.free = data.free;
            compare(freeBox(row).checked, data.free, "The box follows a change made elsewhere");
        }

        function test_popup_box() {
            openScan();
            const item = findChild(parameters, `parameters.value.${rowWith(true)}`).item;
            pageCell.item = item;
            chooseUnreadable();
            pageCell.openContextMenu(pageCell);
            tryVerify(() => pageCell.contextMenu.opened, 5000, "The popup opens");
            const box = pageCell.fitCheckBox;
            verify(box.enabled && box.checked, "The popup shows a free parameter");
            mouseClick(box);
            verify(item.lastError !== "", "the click is refused");
            verify(item.free, "The refused click changes no flag");
            verify(box.checked, "the box shows the flag the parameter holds");
        }
    }
}
