// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest
import QtQuick.Controls

import edi.app

// Preferred orientations shows the structure as Linked structures does: its icon in its colour and a selector of the
// structures the experiment links. One that has an orientation is greyed with the reason.
Item {
    id: root

    width: 1400
    height: 900

    readonly property ExperimentViewModel experiment: Session.project ? Session.project.currentExperiment : null

    LinkedStructureGroup {
        id: linked
        width: 600
        experiment: root.experiment
    }
    PreferredOrientationGroup {
        id: orientations
        x: 700
        width: 600
        experiment: root.experiment
    }
    StructureSelector {
        id: lost
        y: 500
        structureId: "gone"
        names: ["here"]
        missingText: "No 'gone'"
    }

    TestCase {
        name: "OrientationStructure"
        when: windowShown

        function settled() {
            tryVerify(() => !Session.project.calculating && Session.project.readyForEdit(), 60000);
        }
        function selector(row) {
            return findChild(orientations, `preferredOrientation.structureId.${row}`);
        }
        function entry(row, place) {
            const box = selector(row);
            box.popup.open();
            tryVerify(() => box.popup.opened);
            let found = null;
            tryVerify(() => (found = box.popup.contentItem.itemAtIndex(place)) !== null);
            return found;
        }
        function test_the_structure_column() {
            verify(FixedExamples.fixture(Session, "pd-neut-cwl_yalo3-al2o3-spodi"), Session.lastError);
            settled();
            const rows = root.experiment.preferredOrientation;
            const names = [0, 1].map(row => findChild(linked, `linkedStructure.structureId.${row}`).displayText);
            compare(rows.count, 0);
            compare(rows.append(), "");
            settled();
            compare(Array.from(rows.structureNames), names);
            compare(selector(0).displayText, names[0]);
            const icon = findChild(orientations, "preferredOrientation.color.0");
            const like = findChild(linked, "linkedStructure.color.0");
            compare(icon.icon, like.icon);
            verify(Qt.colorEqual(icon.iconColor, like.iconColor));

            // The other structure is free: picked with a click, it takes the row and its colour.
            let other = entry(0, 1);
            verify(other.enabled);
            mouseClick(other);
            settled();
            tryCompare(selector(0), "displayText", names[1]);
            verify(Qt.colorEqual(findChild(orientations, "preferredOrientation.color.0").iconColor, findChild(linked, "linkedStructure.color.1").iconColor));

            // Both have one: the other row's structure is greyed, and nothing is left to add.
            verify(rows.canAppend);
            compare(rows.append(), "");
            settled();
            compare(selector(1).displayText, names[0]);
            other = entry(1, 1);
            verify(!other.enabled);
            compare(other.ToolTip.text, `'${names[1]}' has a preferred orientation already`);
            selector(1).popup.close();
            verify(entry(1, 0).enabled);
            selector(1).popup.close();
            verify(!rows.canAppend);
            verify(!findChild(orientations, "preferredOrientation.append").enabled);
        }
        function test_a_name_that_is_gone() {
            verify(lost.missing);
            compare(lost.displayText, "gone");
            compare(lost.ToolTip.text, "No 'gone'");
            verify(Qt.colorEqual(lost.foregroundColor, "#f00") || lost.foregroundColor.r > lost.foregroundColor.g);
        }
        function cleanup() {
            Session.closeProject();
        }
    }
}
