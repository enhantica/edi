// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app.test 1.0
import edi.app

// The microstructure of a saved project shows in the Peak profile's table only: no group of its own on any tab,
// and every field its models read is under the table.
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
    CategoryListMirror {
        id: categories

        source: group.experiment ? group.experiment.categories : null
    }

    TestCase {
        name: "MicrostructureOnePlace"
        when: windowShown

        function cleanup() {
            Session.closeProject();
        }

        function test_no_group_of_its_own_data() {
            return ["pd-neut-cwl_lbco-hrpt", "pd-neut-cwl_lamn-3t2", "pd-neut-tof_si-sepd", "pd-xray-cwl_lif_single"].map(name => ({
                        tag: name
                    }));
        }
        function test_no_group_of_its_own(data) {
            verify(Session.openProject(TestFiles.url(TestFiles.copyFolder(root.example(data.tag)))), Session.lastError);
            verify(categories.contains("peak_profile"));
            for (const id of ["microstructure", "microstructure_shape", "microstructure_size_coefficient", "microstructure_strain_coefficient"])
                verify(!categories.contains(id), id);
        }

        function test_every_field_is_under_the_table() {
            verify(Session.openProject(TestFiles.url(TestFiles.copyFolder(root.example("pd-neut-cwl_lbco-hrpt")))), Session.lastError);
            compare(findChild(group, "microstructure.list").count, 1);
            const experiment = group.experiment;
            const phase = experiment.microstructureTable.text(0, "structureId");
            const names = kind => {
                const line = experiment.microstructureLines.find(line => line.phase === phase && line.kind === kind);
                return line ? line.fields.count : 0;
            };
            compare(experiment.selectMicrostructure(phase, "size_model", "isotropic"), "");
            compare(experiment.selectMicrostructure(phase, "strain_model", "isotropic"), "");
            compare(names("size"), 2);
            compare(names("strain"), 2);
            compare(experiment.selectMicrostructure(phase, "strain_model", "stephens"), "");
            verify(names("strain") > 2);
            compare(experiment.selectMicrostructure(phase, "size_model", "shape"), "");
            verify(names("size") > 0);
        }
    }
}
