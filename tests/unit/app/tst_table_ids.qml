// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import "ExampleProjects.js" as Examples
import edi.app
import TableIdTests 1.0
import ReportAcceptance 1.0

Item {
    width: 1000
    height: 900
    TableIdFiles {
        id: files
    }
    TestCase {
        name: "StoredTableIds"
        when: windowShown
        function init() {
            failOnWarning(/.*/);
            verify(Examples.fixture(Session, "pd-neut-cwl_cosio-d20"), Session.lastError);
        }
        function cleanup() {
            Session.closeProject();
        }
        function test_example_precondition_rejects_an_unbundled_identity() {
            const checks = [];
            let opened = false;
            const witness = {verify: function(condition, message) { checks.push([condition, message]); }};
            const session = {examples: Session.examples, openExample: function(id) { opened = true; return true; }};
            compare(Examples.bundled(witness, session, "unbundled-precondition"), false, "Example precondition: an absent identity is refused before project input");
            compare(checks.length, 1, "Example precondition: a missing identity emits its own diagnostic");
            compare(checks[0][0], false, "Example precondition: the missing-bundle diagnostic fails");
            verify(checks[0][1].includes("unbundled-precondition"), "Example precondition: the failure names the requested identity");
            compare(opened, false, "Example precondition: refusal cannot reach a native load or later behavioural assertion");
        }
        function waitForSavedExperiment(destination, expectedRows, reason) {
            tryVerify(() => {
                const file = SettingsProof.fileObservation(destination, "experiments/d20.edi");
                return file.exists && expectedRows.test(file.text);
            }, 10000, reason);
        }
        function test_background_identity_delete_and_roundtrip() {
            let points = Session.project.currentExperiment.background;
            verify(points.count >= 2);
            const position = Number(points.text(0, "position"));
            verify(points.setId(0, 'low "angle"'), Session.project.lastError);
            verify(points.setId(1, "high angle"), Session.project.lastError);
            verify(!points.setId(1, 'low "angle"'));
            compare(points.text(1, "id"), "high angle");
            verify(!points.setId(0, ""));
            compare(points.text(0, "id"), 'low "angle"');
            const count = points.count;
            points.remove(1);
            compare(points.count, count - 1);
            compare(points.text(0, "id"), 'low "angle"');
            const destination = SettingsProof.childUrl(files.directory(), "background");
            tryCompare(Session.project, "calculating", false, 10000, "The last edit is calculated before Save as");
            verify(Session.saveAs(destination), Session.lastError);
            waitForSavedExperiment(destination, /^'low "angle"'\s+\S+\s+\S+\s*$/m,
                                   "Save as writes the edited quoted background ID before reopen");
            verify(Session.openProject(destination), Session.lastError);
            points = Session.project.currentExperiment.background;
            compare(points.text(0, "id"), 'low "angle"');
            compare(points.count, count - 1);
            compare(Number(points.text(0, "position")), position);
        }
        function test_exclusion_identity_bounds_delete_and_roundtrip() {
            let regions = Session.project.currentExperiment.excludedRegions;
            const before = regions.count;
            regions.append();
            regions.append();
            verify(regions.setId(before, "left edge"));
            verify(regions.setId(before + 1, "right"));
            verify(regions.setStart(before, 15));
            verify(regions.setEnd(before, 12));
            verify(!regions.setId(before + 1, "left edge"));
            verify(!regions.setId(before, ""));
            regions.remove(before + 1);
            compare(regions.count, before + 1);
            compare(regions.text(before, "id"), "left edge");
            const destination = SettingsProof.childUrl(files.directory(), "excluded-regions");
            tryCompare(Session.project, "calculating", false, 10000, "The last edit is calculated before Save as");
            verify(Session.saveAs(destination), Session.lastError);
            waitForSavedExperiment(destination, /^(?:"left edge"|'left edge')\s+15(?:\.0*)?\s+12(?:\.0*)?\s*$/m,
                                   "Save as writes the edited excluded-region ID and bounds before reopen");
            verify(Session.openProject(destination), Session.lastError);
            regions = Session.project.currentExperiment.excludedRegions;
            compare(regions.text(before, "id"), "left edge");
            compare(regions.count, before + 1);
            compare(Number(regions.text(before, "start")), 15);
            compare(Number(regions.text(before, "end")), 12);
        }
    }
}
