// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtTest

import edi.app
import edi.app.test

// The Measured data table shows the chosen dataset of a scan, also when both datasets have the same number of points.
// The row's text is what Copy row puts on the clipboard.
Item {
    id: root

    width: 900
    height: 700

    readonly property url scan: Qt.resolvedUrl("../../fixtures/correlations/scan-sequential")

    MeasuredRangeGroup {
        id: group

        width: 850
        experiment: Session.project ? Session.project.currentExperiment : null
    }

    TestCase {
        name: "NextDatasetRenewsTheDataTable"
        when: windowShown

        function cleanup() {
            Session.closeProject();
        }

        // Nine points from `x` in steps of 4, the intensities from `y` in steps of 1.
        function file(x, y, su) {
            let text = "";
            for (let i = 0; i < 9; ++i)
                text += `${x + 4 * i} ${y + i} ${su}\n`;
            return text;
        }

        // The position, the intensity and its s.u. in a row's cells.
        function measured(row) {
            const table = findChild(group, "data.list");
            const item = table ? table.itemAtIndex(row) : null;
            return item ? table.rowText(item).split("\t").slice(0, 3).map(Number) : [];
        }

        function choose(index) {
            Session.project.currentExperimentIndex = index;
            tryCompare(Session.project, "currentDatasetIndex", index, 5000, "The dataset is chosen");
            tryVerify(() => !Session.project.calculating, 30000, "The chosen dataset is calculated");
        }

        // The table renews its cells a moment after the choice.
        function shows(row, cells) {
            tryVerify(() => String(measured(row)) === String(cells), 5000, "The table shows the chosen dataset");
        }

        function test_measured_columns() {
            const copy = TestFiles.copyFolder(root.scan);
            verify(TestFiles.writeText(copy + "/experiments/scan/01.xy", file(40, 5, 1)), "The first data file is written");
            verify(TestFiles.writeText(copy + "/experiments/scan/02.xy", file(40.5, 105, 2)), "The second data file is written");
            verify(Session.openProject(TestFiles.url(copy)), "The scan opens");
            tryVerify(() => !Session.project.calculating, 30000, "The scan is calculated");
            choose(0);
            shows(0, [40, 5, 1]);
            shows(2, [48, 7, 1]);

            choose(1);
            shows(0, [40.5, 105, 2]);
            shows(2, [48.5, 107, 2]);

            choose(0);
            shows(0, [40, 5, 1]);
            shows(2, [48, 7, 1]);
        }
    }
}
