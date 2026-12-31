// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest
import edi.app.test 1.0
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
            verify(Session.openProject(TestFiles.url(TestFiles.copyFolder(ExampleRoots.fixedUrl("pd-neut-cwl_yap-spodi_3k/project")))), Session.lastError);
            settled();
            const rows = root.experiment.excludedRegions;
            compare(rows.count, 1);
            compare(findChild(regions, "excludedRegion.id.0").value, "1");
            verify(root.experiment.measuredRange.unmeasured > 0);
            const status = row => findChild(measured, `data.status.${row}`);
            tryVerify(() => status(0) !== null && status(0).status === "excl", 30000);
            compare(status(0).toolTip, "Not measured" + gone);
            const row = 60;  // measured, at 5.00
            const table = findChild(measured, "data.list");
            table.positionViewAtIndex(row, ListView.Beginning);
            tryVerify(() => status(row) !== null);
            compare(status(row).status, "incl");

            compare(rows.append(), "");
            settled();
            verify(rows.setEnd(1, 10));  // the end first: from 0 to the last point nothing would be left to calculate
            settled();
            verify(rows.setStart(1, 0));
            settled();
            compare(rows.count, 2);
            tryCompare(status(row), "status", "excl", 30000);
            compare(status(row).toolTip, "In an excluded region" + gone);
            table.positionViewAtBeginning();
            tryVerify(() => status(0) !== null);
            compare(status(0).toolTip, "Not measured" + gone, "a point that is both");
        }
        // The offset moves the first point, a measured one, to -1°.
        function test_a_point_the_offset_moves_off_the_axis() {
            verify(FixedExamples.fixture(Session, "pd-neut-cwl_lbco-hrpt"), Session.lastError);
            settled();
            const status = row => findChild(measured, `data.status.${row}`);
            tryVerify(() => status(0) !== null && status(0).status === "incl", 30000);
            const offset = root.experiment.instrument.parameterNamed("calib_twotheta_offset");
            offset.value = root.experiment.measuredRange.minimum + 1;
            compare(offset.lastError, "");
            settled();
            tryCompare(status(0), "status", "excl", 30000);
            compare(status(0).toolTip, "Outside 0° to 180° with the 2θ offset applied" + gone);
        }
        function cleanup() {
            Session.closeProject();
        }
    }
}
