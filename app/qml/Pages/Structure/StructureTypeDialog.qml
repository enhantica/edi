// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The Structures table's choices (the owner, 2026-12-08): Symmetry modes, a 2×2 grid of the mode families
// (Displacive, Occupancy, Strain, Magnetic), each a box with its check box, chip and name, Magnetic only for a magnetic
// structure; and Create structure, its Structure and Calculation. A box only records the choice of family on the
// structure (modeFamilies): the modes themselves come later (the owner, 2026-12-08). A change
// of structure asks first, as it rewrites the structure's description, and one Undo restores it; Calculation applies
// at once. The table's Structure and Calculation cells choose through `choose` too.
AppDialog {
    id: dialog
    objectName: creating ? "structures.createDialog" : "structures.typeDialog"

    property ProjectViewModel project: null
    property StructureViewModel structure: null
    property int structureIndex: -1
    property bool creating: true
    // Create structure's choices, applied once it is made.
    property string newCalcMethod: "rietveld"
    property string newKind: "crystal"
    // A structure change waiting for its confirmation: the structure, its row, the axis and the value.
    property StructureViewModel pendingStructure: null
    property int pendingIndex: -1
    property string pendingAxis: ""
    property string pendingToken: ""
    // The magnetic popup of the Structures group.
    signal magneticRequested(StructureViewModel structure, int index)

    // The mode families, in the grid's order; Magnetic only for a magnetic structure.
    readonly property var families: [
        {
            "type": "displ",
            "title": qsTr("Displacive"),
            "text": qsTr("Displacive modes")
        },
        {
            "type": "occ",
            "title": qsTr("Occupancy"),
            "text": qsTr("Occupancy modes")
        },
        {
            "type": "strain",
            "title": qsTr("Strain"),
            "text": qsTr("Strain modes")
        },
        {
            "type": "mag",
            "title": qsTr("Magnetic"),
            "text": qsTr("Magnetic modes")
        }
    ]

    // One family checked or unchecked: the structure's list with it added or taken out.
    function setFamily(family: string, on: bool): void {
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
        structure = null;
        structureIndex = -1;
        newCalcMethod = "rietveld";
        newKind = "crystal";
        open();
    }
    function openModes(structure: StructureViewModel, index: int) {
        creating = false;
        dialog.structure = structure;
        structureIndex = index;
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
        pendingStructure = target;
        pendingIndex = index;
        pendingAxis = axis;
        pendingToken = token;
        confirm.open();
    }
    function applyPending(): void {
        const target = pendingStructure;
        if (!target)
            return;
        if (pendingToken === "magnetic") {
            close();
            magneticRequested(target, pendingIndex);
        } else if (!target.setMagnetic(false)) {
            Session.reportRefusal(target.magneticGroupRefusal);
        }
        pendingAxis = "";
        pendingStructure = null;
    }

    title: creating ? qsTr("Create structure") : qsTr("Symmetry modes")
    modal: true
    standardButtons: creating ? Dialog.Ok | Dialog.Cancel : Dialog.Ok
    onAboutToShow: {
        const ok = standardButton(Dialog.Ok);
        if (ok)
            ok.text = creating ? qsTr("Create") : qsTr("OK");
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
            magneticRequested(made, project.currentStructureIndex);
    }

    // One content root, so the dialog takes its size from what it shows.
    Column {
        // Create structure: its Structure and Calculation, as the table's cells choose them.
        Grid {
            id: createSelectors
            visible: dialog.creating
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
                label: qsTr("Calculation")
                dictionaryOptions: false
                tagFamily: "calculation"
                options: dialog.project ? dialog.project.newStructureCalcMethodOptions : null
                token: dialog.newCalcMethod
                onSelected: token => dialog.choose(null, -1, "calculation", token)
            }
        }

        // Symmetry modes: a titled box per family, its check box, chip and name inside; the title is flush with the box's
        // edge, as every field's title (the owner, 2026-12-08).
        Grid {
            id: modes
            visible: !dialog.creating
            objectName: "structures.typeDialog.modes"
            columns: 2
            columnSpacing: AppSizes.inputSpacing
            // As the Experiment type dialog's rows (ExperimentTypeGroup).
            rowSpacing: AppSizes.groupContentSpacing
            // A field as wide as one of the Experiment type dialog's three columns, and the dialog only as wide as two
            // (the owner, 2026-12-08).
            readonly property real cellWidth: (EaStyle.Sizes.sideBarContentWidth - 2 * columnSpacing) / 3
            width: 2 * cellWidth + columnSpacing

            Repeater {
                model: dialog.families
                delegate: Column {
                    id: family
                    required property var modelData
                    readonly property bool on: dialog.structure !== null && dialog.structure.modeFamilies.indexOf(modelData.type) >= 0
                    readonly property bool allowed: dialog.structure !== null && (modelData.type !== "mag" || dialog.structure.magnetic)
                    objectName: `structures.typeDialog.modes.${modelData.type}`
                    width: modes.cellWidth
                    spacing: EaStyle.Sizes.fontPixelSize * 0.25
                    enabled: allowed

                    EaElements.Label {
                        objectName: `structures.typeDialog.modes.${family.modelData.type}.title`
                        color: EaStyle.Colors.themeForegroundMinor
                        text: family.modelData.title
                    }
                    Rectangle {
                        id: box
                        objectName: `structures.typeDialog.modes.${family.modelData.type}.field`
                        width: parent.width
                        height: EaStyle.Sizes.comboBoxHeight
                        // The combo box's background and border, without its selector (the owner, 2026-12-08).
                        color: EaStyle.Colors.appBarComboBoxBackground
                        border.width: 1
                        border.color: family.allowed ? EaStyle.Colors.appBarComboBoxBorder : EaStyle.Colors.themeBackgroundDisabled
                        radius: 2
                        // The check box placed by its indicator, which sits inside the control at its own offset: the
                        // same gap on its left, top and bottom inside the border (the owner, 2026-12-08).
                        readonly property real gap: Math.max(0, (height - 2 * border.width - check.indicator.height) / 2)
                        EaElements.CheckBox {
                            id: check
                            objectName: `structures.typeDialog.modes.${family.modelData.type}.check`
                            x: box.border.width + box.gap - indicator.x
                            y: box.border.width + box.gap - indicator.y
                            text: ""
                            checked: family.on
                            onToggled: {
                                const wanted = checked;
                                checked = Qt.binding(() => family.on);
                                dialog.setFamily(family.modelData.type, wanted);
                            }
                        }
                        // The chip as far from the indicator as the name from the chip.
                        Row {
                            x: box.border.width + box.gap + check.indicator.width + spacing
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: EaStyle.Sizes.fontPixelSize * 0.6
                            TagChip {
                                objectName: `structures.typeDialog.modes.${family.modelData.type}.tag`
                                readonly property var tag: Session.tag("modes", family.modelData.type)
                                anchors.verticalCenter: parent.verticalCenter
                                ink: !family.allowed ? EaStyle.Colors.themeForegroundDisabled : (EaStyle.Colors.isDarkPalette ? tag.dark : tag.light) || EaStyle.Colors.themeForeground
                                outlined: tag.outlined === true
                                label: tag.label ?? ""
                            }
                            EaElements.Label {
                                objectName: `structures.typeDialog.modes.${family.modelData.type}.text`
                                anchors.verticalCenter: parent.verticalCenter
                                color: family.allowed ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
                                text: family.modelData.text
                            }
                        }
                        HoverHandler {
                            id: modesHover
                        }
                        EaElements.ToolTip {
                            text: family.allowed ? qsTr("Modes are taken against this structure's own parent space group and transform; with no transform only the identity (Γ1) modes exist.") : qsTr("A crystal structure has no magnetic modes: make it magnetic first")
                            requested: modesHover.hovered
                        }
                    }
                }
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
        contentWidth: AppSizes.messagesDialogContentWidth
        onAccepted: dialog.applyPending()
        onRejected: {
            dialog.pendingAxis = "";
            dialog.pendingStructure = null;
        }

        EaElements.Label {
            width: confirm.contentWidth
            wrapMode: Text.Wrap
            text: dialog.pendingToken === "magnetic" ? qsTr("The structure takes the grey group of its space group and gets magnetic moments. Undo brings the crystal back.") : qsTr("The structure takes its magnetic group's space group, and its magnetic moments and form factors are removed. Undo brings them back.")
        }
    }
}
