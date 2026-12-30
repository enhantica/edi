// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app

// A shared second wavelength typed in one experiment is written to every experiment of its group, so it is checked in
// each (ADR-0126): a value one experiment accepts (its ratio is 0) is refused when it would leave another's ratio
// without a second wavelength, and nothing is written.
TestCase {
    id: test

    name: "SharedCalibrationWrite"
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

    function test_a_shared_value_is_checked_in_every_experiment() {
        verify(Session.openProject(lab), Session.lastError);
        tryVerify(() => !Session.project.calculating, 30000);
        verify(Session.project.duplicateExperiment(), Session.project.lastError);
        tryVerify(() => Session.project.experiments.rowCount() === 2, 10000);

        const ratio = item(1, "setup_wavelength_2_to_1_ratio");
        ratio.value = 0;
        compare(ratio.lastError, "");
        compare(ratio.value, 0);

        Session.project.analysis.fittingMode = "joint";
        tryCompare(Session.project.analysis, "fittingMode", "joint");
        const second = item(1, "setup_wavelength_2");
        verify(Session.project.setParametersShared([second], true), Session.project.lastError);
        tryVerify(() => second.shared, 5000);

        second.value = 0;
        verify(second.lastError.indexOf("needs the second wavelength") >= 0, second.lastError);
        compare(second.value, 1.5444);
        compare(item(0, "setup_wavelength_2").value, 1.5444);
        compare(item(0, "setup_wavelength_2_to_1_ratio").value, 0.5);
    }
}
