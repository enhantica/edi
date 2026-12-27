// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// Excluded regions lists the user's regions only. Points that were not measured are counted in Measured range, and in its
// table the struck-out eye says why a point is left out (ADR-0126).
Item {
    id: root

    width: 1400
    height: 900

    readonly property ExperimentViewModel experiment: Session.project ? Session.project.currentExperiment : null

    ExcludedRegionsGroup {
        id: regions
        width: 600
        experiment: root.experiment
    }
    MeasuredRangeGroup {
        id: measured
        x: 700
        width: 600
        experiment: root.experiment
    }

    TestCase {
        name: "PointsLeftOut"
        when: windowShown

        readonly property string gone: ": left out of the calculation and the fit"

        function settled() {
            tryVerify(() => !Session.project.calculating && Session.project.readyForEdit(), 60000);
        }
        // The first points of the file: 2.00 and on have no uncertainty.
        function test_why_a_point_is_left_out() {
            verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_yap-spodi_3k/project")), Session.lastError);
            settled();
            const rows = root.experiment.excludedRegions;
            compare(rows.count, 1);
            compare(findChild(regions, "excludedRegion.id.0").value, "1");
            verify(root.experiment.measuredRange.unmeasured > 0);
            const status = row => findChild(measured, `data.status.${row}`);
            tryVerify(() => status(0) !== null && status(0).status === "excl", 30000);
            compare(status(0).toolTip, "Not measured" + gone);
            let row = 0;
            while (status(row) !== null && status(row).status === "excl")
                compare(status(row++).toolTip, "Not measured" + gone);
            verify(status(row) !== null, "a measured point is in view");
            compare(status(row).status, "incl");

            compare(rows.append(), "");
            settled();
            verify(rows.setStart(1, 0));
            settled();
            verify(rows.setEnd(1, 10));
            settled();
            compare(rows.count, 2);
            tryCompare(status(row), "status", "excl", 30000);
            compare(status(row).toolTip, "In an excluded region" + gone);
            compare(status(0).toolTip, "Not measured" + gone, "a point that is both");
        }
        function cleanup() {
            Session.closeProject();
        }
    }
}
