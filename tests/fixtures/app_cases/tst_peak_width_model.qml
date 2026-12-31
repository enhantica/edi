// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app.test 1.0
import edi.app

// Peak widths, combined or separate (edi ADR-0143): the selector last in the Function row, one field wide, and
// Microstructure only with separate widths.
Item {
    id: root

    width: 900
    height: 900

    function example(name: string): url {
        return ExampleRoots.fixedUrl(`${name}/project`);
    }

    PeakGroup {
        id: group

        width: 640
        experiment: Session.project ? Session.project.currentExperiment : null
    }

    TestCase {
        name: "PeakWidthModel"
        when: windowShown

        function cleanup() {
            Session.closeProject();
        }

        function test_selector_ends_the_function_row() {
            verify(Session.openProject(TestFiles.url(TestFiles.copyFolder(root.example("pd-neut-cwl_lbco-hrpt")))), Session.lastError);
            const widths = findChild(group, "peak_profile.width_model");
            const profile = findChild(group, "peak_profile.function");
            verify(widths.visible);
            compare(widths.parent, profile.parent);
            tryVerify(() => profile.x + profile.width <= widths.x, 2000, "the selector comes after the function");
            fuzzyCompare(widths.width, group.fieldWidth, 0.5);
            compare(widths.label, "Peak widths");
            compare(widths.options.rowCount(), 2);
        }

        function test_separate_to_combined_hides_the_microstructure() {
            verify(Session.openProject(TestFiles.url(TestFiles.copyFolder(root.example("pd-neut-cwl_lbco-hrpt")))), Session.lastError);
            const experiment = group.experiment;
            const microstructure = findChild(group, "peak_profile.section.microstructure");
            const instrument = findChild(group, "peak_profile.section.instrument");
            compare(experiment.widthModel, "combined");
            experiment.widthModel = "separate";
            compare(experiment.lastError, "");
            compare(experiment.widthModel, "separate");
            verify(microstructure.visible);
            verify(instrument.visible);
            experiment.widthModel = "combined";
            compare(experiment.lastError, "");
            compare(experiment.widthModel, "combined");
            verify(!microstructure.visible);
            verify(!instrument.visible);
            experiment.widthModel = "separate";
            compare(experiment.widthModel, "separate");
            verify(microstructure.visible);
        }

        function test_an_anisotropic_model_is_refused_with_its_reason() {
            verify(Session.openProject(TestFiles.url(TestFiles.copyFolder(root.example("pd-neut-cwl_lbco-hrpt")))), Session.lastError);
            const experiment = group.experiment;
            experiment.widthModel = "separate";
            const phase = experiment.microstructureTable.text(0, "structureId");
            compare(experiment.selectMicrostructure(phase, "strain_model", "stephens"), "");
            experiment.widthModel = "combined";
            verify(experiment.lastError.indexOf("stephens") >= 0, experiment.lastError);
            compare(experiment.widthModel, "separate");
        }

        function test_a_project_without_a_microstructure_opens_combined() {
            verify(Session.openProject(root.example("pd-neut-cwl_hs-hrpt")), Session.lastError);
            compare(group.experiment.widthModel, "combined");
            verify(!findChild(group, "peak_profile.section.microstructure").visible);
        }

        function test_an_example_with_a_real_microstructure_opens_separate() {
            verify(Session.openProject(root.example("pd-neut-cwl_lamn-3t2")), Session.lastError);
            compare(group.experiment.widthModel, "separate");
            verify(findChild(group, "peak_profile.section.microstructure").visible);
        }
    }
}
