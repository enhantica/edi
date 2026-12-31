// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app.test 1.0
import edi.app

// One Shared action over several parameters, as the Analysis page's Shared header gives it, is checked whole before it
// changes anything (ADR-0126): a group whose value another experiment refuses leaves every other group of the action
// unshared and every value as it was, in either order; an action every experiment accepts is one Undo step, and a pair
// two of its groups write is accepted in either order.
TestCase {
    id: test

    name: "BulkSharedCalibration"
    when: windowShown

    readonly property url lab: ExampleRoots.fixedUrl("pd-xray-cwl_pbso4-lab/project")

    function cleanup() {
        Session.closeProject();
    }
    function item(index, name) {
        Session.project.currentExperimentIndex = index;
        tryCompare(Session.project, "currentExperimentIndex", index);
        const found = Session.project.currentExperiment.instrument.parameterNamed(name);
        verify(found !== null, name);
        return found;
    }
    function write(index, name, value) {
        const parameter = item(index, name);
        parameter.value = value;
        compare(parameter.lastError, "", name);
        compare(parameter.value, value, name);
    }
    // The X-ray example and its copy, the copy with a single line (second wavelength 0) and its own offset, in a joint
    // fit.
    function openTwo() {
        verify(Session.openProject(TestFiles.url(TestFiles.copyFolder(lab))), Session.lastError);
        tryVerify(() => !Session.project.calculating, 30000);
        verify(Session.project.duplicateExperiment(), Session.project.lastError);
        tryVerify(() => Session.project.experiments.rowCount() === 2, 10000);
        write(1, "setup_wavelength_2_to_1_ratio", 0);
        write(1, "setup_wavelength_2", 0);
        write(1, "calib_twotheta_offset", 0.01);
        Session.project.analysis.fittingMode = "joint";
        tryCompare(Session.project.analysis, "fittingMode", "joint");
    }
    function checkUnchanged() {
        verify(Session.project.lastError.indexOf("needs the second wavelength") >= 0, Session.project.lastError);
        verify(!item(1, "calib_twotheta_offset").shared);
        verify(!item(1, "setup_wavelength_2").shared);
        compare(item(0, "calib_twotheta_offset").value, 0);
        compare(item(0, "setup_wavelength_2").value, 1.5444);
        compare(item(0, "setup_wavelength_2_to_1_ratio").value, 0.5);
    }

    function test_a_refused_group_after_an_accepted_one() {
        openTwo();
        verify(!Session.project.setParametersShared([item(1, "calib_twotheta_offset"), item(1, "setup_wavelength_2")],
                                                   true));
        checkUnchanged();
    }

    function test_b_refused_group_before_an_accepted_one() {
        openTwo();
        verify(!Session.project.setParametersShared([item(1, "setup_wavelength_2"), item(1, "calib_twotheta_offset")],
                                                   true));
        checkUnchanged();
    }

    function test_c_accepted_groups_are_one_undo_step() {
        openTwo();
        write(1, "setup_wavelength", 1.6);
        verify(Session.project.setParametersShared([item(1, "calib_twotheta_offset"), item(1, "setup_wavelength")], true),
               Session.project.lastError);
        tryVerify(() => item(0, "setup_wavelength").shared, 5000);
        verify(item(0, "calib_twotheta_offset").shared);
        compare(item(0, "calib_twotheta_offset").value, 0.01);
        compare(item(0, "setup_wavelength").value, 1.6);

        Session.project.undo();
        tryVerify(() => !item(0, "setup_wavelength").shared, 5000);
        verify(!item(0, "calib_twotheta_offset").shared);
        compare(item(0, "calib_twotheta_offset").value, 0);
        compare(item(0, "setup_wavelength").value, 1.54056);
        compare(item(1, "setup_wavelength").value, 1.6, "the edit before the action stays");
    }

    // The first experiment's pair shared onto the single line: valid as the action leaves it, in either order.
    function sharePair(names) {
        openTwo();
        verify(Session.project.setParametersShared(names.map(name => item(0, name)), true), Session.project.lastError);
        tryVerify(() => item(1, "setup_wavelength_2").shared, 5000);
        verify(item(1, "setup_wavelength_2_to_1_ratio").shared);
        compare(item(1, "setup_wavelength_2").value, 1.5444);
        compare(item(1, "setup_wavelength_2_to_1_ratio").value, 0.5);
    }
    function test_d_pair_second_wavelength_first() {
        sharePair(["setup_wavelength_2", "setup_wavelength_2_to_1_ratio"]);
    }
    function test_e_pair_ratio_first() {
        sharePair(["setup_wavelength_2_to_1_ratio", "setup_wavelength_2"]);
    }
}
