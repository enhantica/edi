// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app

// A value outside its range is refused with the name and units its field shows, never with the file's item name. The
// limits are those of the parameter tables: 0 to 99 Å for a cell length, 0 to 180° for an angle, 0 to 1 for an
// occupancy, 0 to 10 Å² for a B iso, -12 to 12 μB for a moment component.
TestCase {
    name: "RangeRefusals"

    function open(example) {
        verify(Session.openProject(ExampleRoots.fixedUrl(example + "/project")), Session.lastError);
        tryVerify(() => !Session.project.calculating, 30000);
    }
    function cleanup() {
        Session.closeProject();
    }

    function test_a_parameter_data() {
        return [
            {
                tag: "cell.length_a",
                typed: 120,
                refusal: "Length a must lie between 0 and 99 Å"
            },
            {
                tag: "cell.length_a",
                typed: -1,
                refusal: "Length a must lie between 0 and 99 Å"
            },
            {
                tag: "atom_site.La.occupancy",
                typed: 1.5,
                refusal: "Occupancy must lie between 0 and 1"
            },
            {
                tag: "atom_site.La.adp_iso",
                typed: 11,
                refusal: "B iso must lie between 0 and 10 Å²"
            }
        ];
    }
    function test_a_parameter(data) {
        open("pd-neut-cwl_lbco-hrpt");
        const item = Session.project.parameterNamed("lbco." + data.tag);
        verify(item !== null);
        const before = item.value;
        item.value = data.typed;
        compare(item.lastError, data.refusal);
        compare(item.value, before);
    }

    function test_a_moment_component() {
        open("pd-neut-cwl_cosio-d20_2k");
        const moments = Session.project.currentStructure.atomSiteMoments;
        compare(moments.setComponent(0, "crystal_axes", 0, 13), "Mx must lie between -12 and 12 μB");
        compare(moments.refusal, "Mx must lie between -12 and 12 μB");
    }

    // The question a load asks: each answer beside its field.
    function test_a_load_answer() {
        open("pd-neut-cwl_lbco-hrpt");
        const project = Session.project;
        verify(project.loadDataIntoNewExperiment(Qt.resolvedUrl("../../fixtures/background_estimate/meas-lbco-hrpt.xye")), Session.lastError);
        tryVerify(() => project.dataLoadQuestion.active, 15000);
        for (const typed of [0, -1.5])
            compare(project.essentialValueRefusal("instrument.setup_wavelength", typed), "A wavelength must be above 0 Å");
        compare(project.essentialValueRefusal("instrument.setup_wavelength", 1.5), "");
        project.cancelDataLoad();
        tryVerify(() => !project.dataLoadQuestion.active);
        // X-ray data ask for the second line of the tube and its intensity too.
        verify(project.loadDataIntoNewExperiment(Qt.resolvedUrl("../../fixtures/background_estimate/meas-lbco-hrpt.xye"), "powder", "constant wavelength", "xray"), Session.lastError);
        tryVerify(() => project.dataLoadQuestion.active, 15000);
        compare(project.essentialValueRefusal("instrument.setup_wavelength_2", -1), "Wavelength 2 must be at least 0 Å");
        compare(project.essentialValueRefusal("instrument.setup_wavelength_2_to_1_ratio", 1.5), "Intensity ratio 2/1 must lie between 0 and 1");
        project.cancelDataLoad();
    }
}
