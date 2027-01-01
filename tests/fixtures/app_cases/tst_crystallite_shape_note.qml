// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

// A crystallite shape's lengths say platelet or needle on the Form cell, in the dictionary's words.
Item {
    id: root

    width: 900
    height: 700

    readonly property url orthorhombic: FixedExamples.fixtureSource("pd-neut-cwl_lamn-3t2")

    PeakGroup {
        id: group

        width: 640
        experiment: Session.project ? Session.project.currentExperiment : null
    }

    TestCase {
        name: "CrystalliteShapeNote"
        when: windowShown

        function cleanup() {
            Session.closeProject();
        }

        function test_lengths_name_the_shape() {
            verify(Session.openProject(root.orthorhombic), Session.lastError);
            const experiment = group.experiment;
            compare(experiment.selectMicrostructure("LaMnO3", "size_model", "shape"), "");
            tryVerify(() => findChild(group, "microstructure.form.0") !== null);
            const cell = findChild(group, "microstructure.form.0").parent;
            const lengths = ["length_1", "length_2", "length_3"].map(name => experiment.shapeFields.parameterNamed(name));
            verify(lengths.every(length => length !== null));
            const set = values => values.forEach((value, i) => lengths[i].value = value);

            set([500, 500, 500]);
            tryCompare(cell, "hint", "");
            failOnWarning(/dictionary:/);
            set([100, 500, 500]);
            tryCompare(cell, "hint", "Platelet");
            set([100, 100, 500]);
            tryCompare(cell, "hint", "Needle");
        }
    }
}
