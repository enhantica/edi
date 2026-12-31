// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The Structures table's choices (the owner, 2026-12-08): Create structure, its Structure and Calculation; and the
// mode families the table's Modes menu lists (the owner, 2026-12-08: a menu with check boxes, not a dialog), Magnetic
// only for a magnetic structure. A family only records the choice on the structure (modeFamilies): the modes
// themselves come later. A change of structure asks first, as it rewrites the structure's description, and one Undo restores it; Calculation applies
// at once. The table's Structure and Calculation cells choose through `choose` too.
AppDialog {
    id: dialog
    objectName: "structures.createDialog"

    property ProjectViewModel project: null
    property bool creating: true
    // Create structure's choices, applied once it is made.
    property string newCalcMethod: "rietveld"
    property string newKind: "crystal"
    // A structure change waiting for its confirmation: the structure, its row (RowTableModel.keptRow), the axis and the
    // value. A structure removed meanwhile takes the question with it.
    property StructureViewModel pendingStructure: null
    onPendingStructureChanged: if (pendingStructure === null)
        confirm.close()
    property var pendingRow: null
    property string pendingAxis: ""
    property string pendingToken: ""
    // The structure that was selected when the row's menu opened.
    property var selectedRow: null
    // The magnetic popup of the Structures group; `selected` is -1 for a structure just created.
    signal magneticRequested(StructureViewModel structure, int index, int selected)

    // The mode families, in the Modes menu's order; Magnetic only for a magnetic structure.
    readonly property var families: [
        {
            "type": "displ",
            "title": qsTr("Displacive"),
            "text": Session.categoryTitle("iso_displacivemode")
        },
        {
            "type": "occ",
            "title": qsTr("Occupancy"),
            "text": Session.categoryTitle("iso_occupancymode")
        },
        {
            "type": "strain",
            "title": qsTr("Strain"),
            "text": Session.categoryTitle("iso_strainmode")
        },
        {
            "type": "mag",
            "title": qsTr("Magnetic"),
            "text": Session.categoryTitle("iso_magneticmode")
        }
    ]

    // One family checked or unchecked: the structure's list with it added or taken out, one Undo step.
    function setFamily(structure: StructureViewModel, family: string, on: bool): void {
        if (!structure)
            return;
        const families = structure.modeFamilies.filter(item => item !== family);
        if (on)
            families.push(family);
        const refusal = structure.setModeFamilies(families);
        if (refusal !== "")
            Session.reportRefusal(refusal);
    }
    function openCreate() {
        creating = true;
        newCalcMethod = "rietveld";
        newKind = "crystal";
        open();
    }
    // A choice for `target` (the dialog's structure, or a table row's): Calculation applies at once, a structure
    // change asks first.
    function choose(target: StructureViewModel, index: int, axis: string, token: string): void {
        if (creating && target === null) {
            if (axis === "calculation")
                newCalcMethod = token;
            else if (axis === "structure")
                newKind = token;
            return;
        }
        if (!target)
            return;
        if (axis === "calculation") {
            if (token !== target.calcMethod && !target.setCalcMethod(token))
                Session.reportRefusal(target.calcMethodRefusal);
            return;
        }
        if (!project.takesChanges())
            return;
        pendingStructure = target;
        pendingRow = project.structures.keptRow(index);
        pendingAxis = axis;
        pendingToken = token;
        confirm.open();
    }
    function applyPending(): void {
        const target = pendingStructure;
        if (!target || !project.takesChanges())
            return;
        if (pendingToken === "magnetic") {
            close();
            magneticRequested(target, pendingRow.row, selectedRow?.row ?? -1);
        } else if (!target.setMagnetic(false)) {
            Session.reportRefusal(target.magneticGroupRefusal);
        }
        pendingAxis = "";
        pendingStructure = null;
    }

    title: qsTr("Create structure")
    // Modeless in a tutorial, whose card and Next are outside it.
    modal: !AppState.tutorialRunning
    standardButtons: Dialog.Ok | Dialog.Cancel
    onAboutToShow: {
        const ok = standardButton(Dialog.Ok);
        if (ok) {
            ok.text = qsTr("Create");
            // Named so a lesson step can point at it.
            ok.objectName = "structures.createDialog.create";
        }
    }
    onAccepted: {
        if (!creating || !project || !project.createStructure())
            return;
        const made = project.currentStructure;
        if (!made)
            return;
        if (newCalcMethod !== "rietveld" && !made.setCalcMethod(newCalcMethod))
            Session.reportRefusal(made.calcMethodRefusal);
        if (newKind === "magnetic")
            magneticRequested(made, project.currentStructureIndex, -1);
    }

    // One content root, so the dialog takes its size from what it shows.
    Column {
        // Create structure: its Structure and Calculation, as the table's cells choose them.
        Grid {
            id: createSelectors
            objectName: "structures.createDialog.type"
            columns: 2
            columnSpacing: AppSizes.inputSpacing
            width: EaStyle.Sizes.sideBarContentWidth
            readonly property real cellWidth: (width - columnSpacing) / 2

            SelectorField {
                objectName: "structures.createDialog.type.structure"
                width: createSelectors.cellWidth
                label: qsTr("Structure")
                dictionaryOptions: false
                tagFamily: "structure"
                options: dialog.project ? dialog.project.newStructureKindOptions : null
                token: dialog.newKind
                onSelected: token => dialog.choose(null, -1, "structure", token)
            }
            SelectorField {
                objectName: "structures.createDialog.type.calculation"
                width: createSelectors.cellWidth
                uid: "structure.calc_method"
                label: Session.categoryTitle("structure")
                dictionaryOptions: false
                tagFamily: "calculation"
                options: dialog.project ? dialog.project.newStructureCalcMethodOptions : null
                token: dialog.newCalcMethod
                onSelected: token => dialog.choose(null, -1, "calculation", token)
            }
        }
    }

    // The structure change's confirmation, outside the content so it adds nothing to the dialog's size.
    readonly property AppDialog confirm: AppDialog {
        id: confirm
        objectName: "structures.typeDialog.confirm"
        parent: Overlay.overlay
        modal: true
        title: qsTr("Change the structure")
        standardButtons: Dialog.Ok | Dialog.Cancel
        contentWidth: AppSizes.fittedWidth([confirmText])
        onAccepted: dialog.applyPending()
        onRejected: {
            dialog.pendingAxis = "";
            dialog.pendingStructure = null;
        }

        EaElements.Label {
            id: confirmText
            width: confirm.contentWidth
            wrapMode: Text.Wrap
            text: dialog.pendingToken === "magnetic" ? qsTr("The structure takes the grey group of its space group and gets magnetic moments. Undo brings the crystal back.") : qsTr("The structure loses its magnetic moments, form factors and magnetic modes. If the crystal setting has different symmetry operations, distortion modes are cleared and their values are kept on the sites and cell. Undo restores the previous description.")
        }
    }
}
