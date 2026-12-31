// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

// The Magnetic reflections group on Extra (edi ADR-0138): one row per linked structure with moments, Auto showing the
// d derived from the form factors, Manual starting from it and taking a typed d, Full showing the smallest measured d,
// each change one Undo step.
TestCase {
    id: test

    name: "MagneticReflections"
    when: windowShown

    readonly property url example: FixedExamples.fixtureSource("pd-neut-cwl_nio-d20_synthetic")
    // Co2+ with a free dipole coefficient: Auto derives no d.
    readonly property url dipole: FixedExamples.fixtureSource("pd-neut-cwl_cosio-d20_2k")
    readonly property url singleCrystal: FixedExamples.fixtureSource("sc-neut-cwl_cosio-heidi")

    function init() {
        verify(Session.openProject(example), Session.lastError);
        tryVerify(() => !Session.project.calculating, 30000, "the calculation settles");
    }
    function cleanup() {
        Session.closeProject();
    }
    function rows() {
        return Session.project.currentExperiment.magneticReflections;
    }
    function settled() {
        tryVerify(() => !Session.project.calculating, 30000, "the calculation settles");
    }

    function test_a_linked_magnetic_structure_has_a_row() {
        verify(Session.project.currentExperiment.categories.contains("magnetic_reflections"), "a magnetic powder pattern offers the group");
        compare(rows().count, 1, "one magnetic link, one row");
        compare(rows().text(0, "structureId"), "nio", "the row names its structure");
        compare(rows().text(0, "mode"), "auto", "a new link starts on Auto");
        verify(parseFloat(rows().text(0, "minD")) > 0, "Auto shows the derived d");
    }
    function test_the_row_shows_its_colour_and_reflection_count() {
        compare(rows().text(0, "colorIndex"), "0", "the structure's colour, as on Main");
        const all = parseInt(rows().text(0, "reflectionsAll"));
        const auto = parseInt(rows().text(0, "reflections"));
        verify(auto > 0 && auto <= all, "Auto keeps some of the magnetic reflections");
        verify(rows().setMode(0, "manual"), "Manual is reachable");
        verify(rows().setMinD(0, 1.5), "a positive d is taken");
        settled();
        verify(parseInt(rows().text(0, "reflections")) < auto, "a larger d keeps fewer");
        compare(parseInt(rows().text(0, "reflectionsAll")), all, "the count with no limit stays");
        verify(rows().setMode(0, "full"), "Full is reachable");
        settled();
        compare(parseInt(rows().text(0, "reflections")), all, "Full keeps every one");
    }
    function test_a_typed_d_is_refused_on_auto() {
        verify(!rows().setMinD(0, 1.5), "Full takes no typed d");
        compare(rows().text(0, "mode"), "auto", "undo returns to Auto");
    }
    function startsBelow(shown, message) {
        // Uncut Auto and Full show the measured range's smallest d; Manual starts from the
        // calculation's own span, a little lower, so the pattern does not change.
        const start = parseFloat(rows().text(0, "minD"));
        verify(start <= parseFloat(shown) && start > 0.9 * parseFloat(shown), message);
    }
    function test_manual_starts_from_the_derived_d() {
        // NiO derives no d: Auto cuts nothing and shows the measured range's smallest d.
        const derived = rows().text(0, "minD");
        verify(rows().setMode(0, "manual"), "Manual is reachable");
        settled();
        compare(rows().text(0, "mode"), "manual", "the mode is Manual");
        startsBelow(derived, "Manual starts at the shown d or just below it");
        verify(rows().setMinD(0, 1.5), "a positive d is taken");
        settled();
        compare(parseFloat(rows().text(0, "minD")), 1.5, "the typed d is shown");
        verify(!rows().setMinD(0, -1), "a d is positive");
        Session.project.undo();
        settled();
        startsBelow(derived, "undo returns to the starting d");
        Session.project.undo();
        settled();
        compare(rows().text(0, "mode"), "auto", "switching to Manual is one step");
        compare(rows().text(0, "minD"), derived, "back on Auto the shown d is unchanged");
    }
    function test_full_shows_the_smallest_measured_d() {
        const derived = rows().text(0, "minD");
        verify(rows().setMode(0, "full"), "Full is reachable");
        settled();
        compare(rows().text(0, "mode"), "full", "the mode is Full");
        // Bragg's law at the highest measured angle of d20.edi: 1.87 Å / (2 sin 75°), no 2θ offset.
        fuzzyCompare(parseFloat(rows().text(0, "minD")), 1.87 / (2 * Math.sin(75 * Math.PI / 180)), 1e-4, "Full shows the measured range's smallest d");
        verify(!rows().setMinD(0, 1.5), "Full takes no typed d");
        verify(rows().setMode(0, "manual"), "Manual is reachable from Full");
        settled();
        startsBelow(derived, "Manual starts as from Auto, also from Full");
        Session.project.undo();
        settled();
        compare(rows().text(0, "mode"), "full", "undo returns to Full");
        Session.project.undo();
        settled();
        compare(rows().text(0, "mode"), "auto", "a second undo returns to Auto");
        compare(rows().text(0, "minD"), derived, "back on Auto the shown d is unchanged");
    }
    function reopen(url) {
        Session.closeProject();
        verify(Session.openProject(url), Session.lastError);
        settled();
    }
    function test_manual_with_nothing_derived_starts_from_the_measured_range() {
        reopen(dipole);
        compare(rows().count, 1, "one magnetic link, one row");
        compare(rows().text(0, "mode"), "auto", "the link starts on Auto");
        const measured = rows().text(0, "minD");
        // As the chart's d axis converts the highest raw angle of d20.edi, 150.6953°, at 1.87 Å; its
        // 0.29433° zero offset is not subtracted (that would give 0.9671 Å).
        fuzzyCompare(parseFloat(measured), 1.87 / (2 * Math.sin(150.6953 / 2 * Math.PI / 180)), 1e-4, "with nothing derived, Auto shows the measured axis's smallest d");
        compare(Number(measured).toFixed(4), "0.9664", "four places, as the table shows it");
        verify(rows().setMode(0, "manual"), "Manual is reachable with nothing derived");
        settled();
        compare(rows().text(0, "mode"), "manual", "the mode is Manual");
        startsBelow(measured, "it starts from the calculation's span of the measured range");
        verify(rows().setMinD(0, 1.2), "a positive d is taken");
        settled();
        compare(parseFloat(rows().text(0, "minD")), 1.2, "the typed d is shown");
    }
    function test_a_single_crystal_offers_no_group() {
        reopen(singleCrystal);
        verify(!Session.project.currentExperiment.categories.contains("magnetic_reflections"), "a single crystal lists its measured reflections: no magnetic d limit");
        compare(rows().count, 0, "a single crystal has no rows");
    }
}
