// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtQuick.Controls
import QtTest

import edi.app

// A structure disabled in Linked structures: its Microstructure row is greyed with its selectors disabled, its models
// kept, and enabling it gives them back.
Item {
    id: root

    width: 900
    height: 700

    readonly property url twoPhases: FixedExamples.fixtureSource("pd-neut-cwl_yalo3-al2o3-spodi")

    MicrostructureTable {
        id: table

        width: 640
        experiment: Session.project ? Session.project.currentExperiment : null
        rows: experiment ? experiment.microstructureTable : null
        prefix: "microstructure"
        choiceOptions: experiment ? {
            "size_model": experiment.sizeModelOptions,
            "strain_model": experiment.strainModelOptions
        } : ({})
    }

    TestCase {
        name: "MicrostructureDisabledRows"
        when: windowShown

        function init() {
            verify(Session.openProject(root.twoPhases), Session.lastError);
            tryCompare(table, "count", 2);
        }

        function cleanup() {
            Session.closeProject();
        }

        function selectors(row) {
            return ["size_model", "strain_model"].map(name => findChild(table, `microstructure.${name}.${row}`));
        }

        function test_disabled_structure_greys_its_row() {
            const links = table.experiment.linkedStructures;
            compare(table.experiment.selectMicrostructure(table.rows.text(1, "structureId"), "size_model", "isotropic"), "");
            const before = selectors(1).map(box => box.displayText);
            verify(selectors(1).every(box => box.enabled));

            verify(links.setEnabled(1, false));
            tryVerify(() => selectors(1).every(box => !box.enabled));
            verify(selectors(0).every(box => box.enabled));
            compare(selectors(1).map(box => box.displayText), before);
            const name = findChild(table, "microstructure.structureId.1");
            compare(name.ToolTip.text, "Disabled in Linked structures");
            tryVerify(() => !Qt.colorEqual(name.color, findChild(table, "microstructure.structureId.0").color));

            verify(links.setEnabled(1, true));
            tryVerify(() => selectors(1).every(box => box.enabled));
            compare(selectors(1).map(box => box.displayText), before);
            compare(name.ToolTip.text, "");
        }
    }
}
