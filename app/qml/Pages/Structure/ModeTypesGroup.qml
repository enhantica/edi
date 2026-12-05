// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// Atom-based or Mode-based, per mode type, for a structure with a parent record (edi ADR-0078). Mode-based describes
// it by the parent's modes of that type, with the amplitudes that give it from a reference (ISODISTORT's method 4):
// the parent record's undistorted positions and averaged cell, or another structure in the parent's cell and
// group. Its values do not change either way; each type's own group goes back to atom-based.
Column {
    id: group

    property StructureViewModel structure: null
    readonly property ProjectViewModel project: Session.project
    readonly property var types: ["displacive", "occupancy", "strain"]
    readonly property var typeNames: [qsTr("Displacive"), qsTr("Occupancy"), qsTr("Strain")]
    // The other structures a structure can be decomposed from, after its own parent record.
    readonly property var parents: {
        const out = [qsTr("Its parent record")];
        const count = project ? project.structures.count : 0;
        for (let i = 0; i < count; ++i) {
            const other = project.structureAt(i);
            if (other && other !== structure)
                out.push(other.name);
        }
        return out;
    }
    property string refusal: ""

    spacing: AppSizes.groupContentSpacing

    Repeater {
        model: group.types
        delegate: Row {
            id: typeRow

            required property string modelData
            required property int index
            // Read again whenever the structure publishes, as its Type column is.
            readonly property bool modeBased: {
                if (!group.structure || !group.structure.modeBased)
                    return false;
                return group.structure.hasModes(modelData);
            }

            spacing: AppSizes.groupContentSpacing

            EaElements.Label {
                anchors.verticalCenter: parent.verticalCenter
                width: EaStyle.Sizes.fontPixelSize * 7
                text: group.typeNames[typeRow.index]
            }
            EaElements.Label {
                anchors.verticalCenter: parent.verticalCenter
                width: EaStyle.Sizes.fontPixelSize * 7
                objectName: `modeTypes.${typeRow.modelData}.state`
                text: typeRow.modeBased ? qsTr("Mode-based") : qsTr("Atom-based")
                color: typeRow.modeBased ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
            }
            EaElements.ComboBox {
                id: parentBox

                objectName: `modeTypes.${typeRow.modelData}.parent`
                width: EaStyle.Sizes.fontPixelSize * 12
                enabled: !typeRow.modeBased
                model: group.parents
                ToolTip.text: qsTr("Where the reference comes from: the parent record, or a parent structure to decompose this one from")
                ToolTip.visible: hovered
                ToolTip.delay: 300
            }
            // The sidebar's action button, as the Structures group's: the plain Button draws as bare text here.
            EaElements.SideBarButton {
                objectName: `modeTypes.${typeRow.modelData}.convert`
                anchors.verticalCenter: parent.verticalCenter
                width: EaStyle.Sizes.fontPixelSize * 10
                fontIcon: "sync-alt"
                text: typeRow.modeBased ? qsTr("Atom-based") : qsTr("Mode-based")
                ToolTip.text: typeRow.modeBased ? qsTr("Drop the %1 modes: the structure keeps the values they give, as plain atom parameters").arg(typeRow.modelData) : qsTr("Describe the structure by the parent's %1 modes and their amplitudes").arg(typeRow.modelData)
                onClicked: {
                    const parentStructure = parentBox.currentIndex > 0 ? group.project.structureAt(group.project.structureIndex(group.parents[parentBox.currentIndex])) : null;
                    group.refusal = group.structure.setModeBased(typeRow.modelData, !typeRow.modeBased, parentStructure);
                }
            }
        }
    }

    EaElements.Label {
        visible: group.refusal !== ""
        width: parent.width
        wrapMode: Text.Wrap
        text: group.refusal
        color: EaStyle.Colors.red
    }
}
