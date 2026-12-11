// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// The Magnetic reflections group on Extra (edi ADR-0137): one row per linked structure with moments, Auto showing the
// d derived from the form factors, Manual starting from it and taking a typed d, Full showing the smallest measured d,
// each change one Undo step.
TestCase {
    id: test

    name: "MagneticReflections"
    when: windowShown

    readonly property url example: Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_nio-d20_synthetic/project")

    function init() {
        verify(Session.openProject(example), Session.lastError);
        tryVerify(() => !Session.project.calculating, 30000);
    }
    function cleanup() {
        Session.closeProject();
    }
    function rows() {
        return Session.project.currentExperiment.magneticReflections;
    }
    function settled() {
        tryVerify(() => !Session.project.calculating, 30000);
    }

    function test_a_linked_magnetic_structure_has_a_row() {
        verify(Session.project.currentExperiment.categories.contains("magnetic_reflections"));
        compare(rows().count, 1);
        compare(rows().text(0, "structureId"), "nio");
        compare(rows().text(0, "mode"), "auto");
        verify(parseFloat(rows().text(0, "minD")) > 0, "Auto shows the derived d");
    }
    function test_a_typed_d_is_refused_on_auto() {
        verify(!rows().setMinD(0, 1.5));
        compare(rows().text(0, "mode"), "auto");
    }
    function test_manual_starts_from_the_derived_d() {
        const derived = rows().text(0, "minD");
        verify(rows().setMode(0, "manual"));
        settled();
        compare(rows().text(0, "mode"), "manual");
        compare(rows().text(0, "minD"), derived);
        verify(rows().setMinD(0, 1.5));
        settled();
        compare(parseFloat(rows().text(0, "minD")), 1.5);
        verify(!rows().setMinD(0, -1), "a d is positive");
        Session.project.undo();
        settled();
        compare(rows().text(0, "minD"), derived);
        Session.project.undo();
        settled();
        compare(rows().text(0, "mode"), "auto", "switching to Manual is one step");
        compare(rows().text(0, "minD"), derived);
    }
    function test_full_shows_the_smallest_measured_d() {
        const derived = rows().text(0, "minD");
        verify(rows().setMode(0, "full"));
        settled();
        compare(rows().text(0, "mode"), "full");
        verify(parseFloat(rows().text(0, "minD")) > 0, "Full shows the measured range's smallest d");
        verify(!rows().setMinD(0, 1.5), "Full takes no typed d");
        verify(rows().setMode(0, "manual"));
        settled();
        compare(rows().text(0, "minD"), derived, "Manual starts from the derived d, also from Full");
        Session.project.undo();
        settled();
        compare(rows().text(0, "mode"), "full");
        Session.project.undo();
        settled();
        compare(rows().text(0, "mode"), "auto");
        compare(rows().text(0, "minD"), derived);
    }
}
