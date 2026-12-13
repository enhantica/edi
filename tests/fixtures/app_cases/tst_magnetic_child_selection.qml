// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtTest

import edi.app

// The magnetic analysis opened from a Crystal row's Structure cell starts from the selected child's propagation
// vectors, also when another child of the same Crystal has others.
Item {
    id: root

    width: 900
    height: 700

    readonly property url fixtures: Qt.resolvedUrl("../magnetic_k_set/")

    StructuresGroup {
        id: structures

        width: 640
        project: Session.project
    }

    TestCase {
        id: test

        name: "MagneticChildSelection"
        when: windowShown

        property int parentRow: -1
        property var children: []

        function init() {
            verify(Session.openProject(root.fixtures + "gui/nio"), Session.lastError);
            const project = Session.project;
            const parents = root.fixtures + "published_same_star/parents/";
            verify(project.loadStructure(parents + "orbit_parent.edi"));
            parentRow = project.currentStructureIndex;
            verify(project.loadStructure(parents + "orbit_special.edi"));
            const first = project.currentStructureIndex;
            // The same one-atom cell doubled along b instead of a: the second child, k = (0, 1/2, 0).
            verify(project.duplicateStructure());
            const second = project.currentStructureIndex;
            const text = project.structureAt(second).text;
            const along = text.text.replace(/(_cell\.length_a\s+)8\b/, "$14").replace(/(_cell\.length_b\s+)5\b/, "$110").replace("2a,b,c;0,0,0", "a,2b,c;0,0,0").replace("1/2,0,0", "0,1/2,0").replace("x+1/2,y,z,-1", "x,y+1/2,z,-1");
            compare(project.applyText(text.file, along), "");
            children = [first, second];
        }
        function cleanup() {
            const popup = findChild(root.Overlay.overlay, "structures.magneticPopup");
            if (popup) {
                popup.close();
                tryVerify(() => findChild(root.Overlay.overlay, "structures.magneticPopup") === null);
            }
            Session.closeProject();
        }
        function cell(name) {
            tryVerify(() => findChild(structures, name) !== null);
            const item = findChild(structures, name);
            waitForItemPolished(structures);
            tryVerify(() => item.width > 0 && item.mapToItem(structures, 0, 0).y > 0);
            return item;
        }
        function test_structure_cell_starts_from_the_selected_child_data() {
            const rows = [];
            for (const child of [0, 1])
                for (const route of ["selected", "Crystal name in editing", "Crystal made current meanwhile"])
                    rows.push({
                        tag: `child ${child + 1}, ${route}`,
                        child: child,
                        route: route
                    });
            return rows;
        }
        function test_structure_cell_starts_from_the_selected_child(data) {
            const project = Session.project;
            const child = children[data.child];
            const wanted = project.confirmedMagneticAnalysisInput(child, parentRow).members;
            const other = project.confirmedMagneticAnalysisInput(children[1 - data.child], parentRow).members;
            compare(wanted.length, 1);
            compare(other.length, 1);
            verify(other[0] !== wanted[0], "The children have different vectors");
            if (data.route === "Crystal name in editing") {
                // The Crystal's name keeps the keyboard focus while the child is chosen in the main area.
                mouseClick(cell(`structures.name.${parentRow}`));
                tryCompare(project, "currentStructureIndex", parentRow);
                project.currentStructureIndex = child;
            } else {
                mouseClick(cell(`structures.name.${child}`));
                tryCompare(project, "currentStructureIndex", child);
            }

            const chip = cell(`structures.structure.${parentRow}`);
            mouseClick(chip);
            const option = findChild(chip, `${chip.objectName}.option.magnetic`);
            verify(option !== null);
            tryVerify(() => option.visible && option.enabled && option.height > 0);
            mouseClick(option);
            const confirm = findChild(structures, "structures.typeDialog.confirm");
            verify(confirm !== null);
            tryVerify(() => confirm.opened);
            if (data.route === "Crystal made current meanwhile")
                project.currentStructureIndex = parentRow;
            mouseClick(confirm.standardButton(Dialog.Ok));
            tryVerify(() => findChild(root.Overlay.overlay, "structures.magneticPopup") !== null);
            const popup = findChild(root.Overlay.overlay, "structures.magneticPopup");
            compare(popup.structureIndex, parentRow);
            compare(String(popup.initialMembers), String(wanted));
        }
    }
}
