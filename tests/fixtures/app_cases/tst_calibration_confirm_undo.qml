// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

// Undo of a calibration edit restores whether the value was supplied, not only its number (ADR-0126): a new
// experiment's start wavelength confirmed unchanged is one Undo step, and Undo makes it a start value again; after a
// changed number, Undo restores both.
TestCase {
    id: test

    name: "CalibrationConfirmUndo"
    when: windowShown

    readonly property url lbco: FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt")

    function cleanup() {
        Session.closeProject();
    }
    function freshWavelength() {
        verify(Session.openProject(lbco), Session.lastError);
        tryVerify(() => !Session.project.calculating, 30000);
        verify(Session.project.createExperiment(), Session.project.lastError);
        tryVerify(() => Session.project.experiments.rowCount() === 2, 10000);
        Session.project.currentExperimentIndex = 1;
        tryCompare(Session.project, "currentExperimentIndex", 1);
        const item = Session.project.currentExperiment.instrument.parameterNamed("setup_wavelength");
        verify(item !== null);
        verify(item.placeholder, "a new experiment's wavelength is a start value");
        return item;
    }

    function test_a_confirming_the_start_value_is_undone() {
        const item = freshWavelength();
        const start = item.value;
        item.value = start;
        compare(item.lastError, "");
        verify(!item.placeholder);
        verify(Session.project.canUndo, "the confirmation is an Undo step");
        Session.project.undo();
        tryVerify(() => item.placeholder, 5000, "Undo makes it a start value again");
        compare(item.value, start);
    }
    function test_b_undo_of_a_changed_number_restores_the_marker() {
        const item = freshWavelength();
        const start = item.value;
        item.value = start + 0.25;
        compare(item.lastError, "");
        verify(!item.placeholder);
        Session.project.undo();
        tryCompare(item, "value", start);
        tryVerify(() => item.placeholder, 5000, "Undo makes it a start value again");
    }
}
