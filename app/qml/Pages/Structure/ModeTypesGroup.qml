// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app

// How each mode type describes a structure with a parent record (edi ADR-0078), as a table like the Structures one: a
// numbered row per type, with dropdowns for Description and the reference Parent of each distortion.
Column {
    id: group

    property StructureViewModel structure: null
    readonly property ProjectViewModel project: Session.project
    // A magnetic structure's moments are a mode type too, listed first.
    readonly property var types: structure && structure.magnetic ? ["magnetic", "displacive", "occupancy", "strain"] : ["displacive", "occupancy", "strain"]
    readonly property var typeNames: ({
            "magnetic": qsTr("Magnetic"),
            "displacive": qsTr("Displacive"),
            "occupancy": qsTr("Occupancy"),
            "strain": qsTr("Strain")
        })
    readonly property var descriptions: [qsTr("Atom-based"), qsTr("Mode-based")]
    // The parents a type can be decomposed from: the parent record, then the project's other structures.
    readonly property string parentRecord: {
        const parentGroup = structure ? structure.parentGroup.name_h_m_alt : "";
        return parentGroup !== "" ? qsTr("%1 parent record").arg(parentGroup) : qsTr("Parent record");
    }
    readonly property string chooseParent: qsTr("Choose parent")
    readonly property var parentChoices: {
        const out = [null];
        const count = project ? project.structures.count : 0;
        for (let i = 0; i < count; ++i) {
            const other = project.structureAt(i);
            if (other && other !== structure)
                out.push(other);
        }
        return out;
    }
    readonly property var parents: parentChoices.map(other => other ? other.name : parentRecord)

    function parentStructure(index: int): StructureViewModel {
        return group.parentChoices[index] ?? null;
    }

    spacing: AppSizes.groupContentSpacing

    DataTable {
        id: table

        objectName: "modeTypes.list"
        sourceModel: group.types

        // A selector column as wide as its widest option and the arrow, as the Structures table's.
        function selectorWidth(options: var): real {
            return Math.ceil(Math.max(0, ...options.map(option => selectorMetrics.advanceWidth(option)))) + EaStyle.Sizes.fontPixelSize * 2.5;
        }
        FontMetrics {
            id: selectorMetrics
            font.family: EaStyle.Fonts.fontFamily
            font.pixelSize: EaStyle.Sizes.fontPixelSize
        }
        columnKinds: ["index", "text", selectorWidth(group.descriptions), selectorWidth(group.parents.concat(group.chooseParent))]

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Type")
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Description")
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Parent")
            }
        }

        delegate: TableRow {
            id: row

            required property string modelData
            // Read again whenever the structure publishes, as the Structures table's Type is.
            readonly property bool modeBased: group.structure !== null && group.structure.modeBased && group.structure.hasModes(modelData)
            readonly property int parentIndex: {
                const index = group.structure?.modeParentIndices[modelData];
                if (index === undefined)
                    return 0;
                return index < 0 ? -1 : group.parentChoices.indexOf(group.project.structureAt(index));
            }

            objectName: `modeTypes.row.${index}`
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `modeTypes.${row.modelData}.type`
                text: group.typeNames[row.modelData]
            }
            // Mode-based uses the chosen reference. Atom-based keeps the values the modes give.
            ComboCell {
                SearchableComboBox {
                    objectName: `modeTypes.${row.modelData}.description`
                    horizontalAlignment: Text.AlignLeft
                    inTable: true
                    anchors.verticalCenter: parent.verticalCenter
                    model: group.descriptions
                    currentIndex: row.modeBased ? 1 : 0
                    ToolTip.text: row.modeBased ? qsTr("Described by the parent's %1 modes and their amplitudes; Atom-based drops the modes and keeps the values they give").arg(row.modelData) : qsTr("Described by its atoms; Mode-based decomposes it from the chosen parent into the parent's %1 modes, keeping its values").arg(row.modelData)
                    onActivated: index => {
                        currentIndex = Qt.binding(() => row.modeBased ? 1 : 0);
                        if (!group.structure || (index === 1) === row.modeBased)
                            return;
                        const parent = index === 1 ? group.parentStructure(row.parentIndex) : null;
                        const refusal = group.structure.setModeBased(row.modelData, index === 1, parent);
                        if (refusal !== "")
                            Session.reportRefusal(refusal);
                    }
                }
            }
            // A magnetic family's reference is the zero moment.
            ComboCell {
                SearchableComboBox {
                    objectName: `modeTypes.${row.modelData}.parent`
                    visible: row.modelData !== "magnetic"
                    horizontalAlignment: Text.AlignLeft
                    inTable: true
                    anchors.verticalCenter: parent.verticalCenter
                    model: group.parents
                    currentIndex: row.parentIndex
                    displayText: row.parentIndex < 0 ? group.chooseParent : currentText
                    ToolTip.text: qsTr("The reference the amplitudes are measured from: the parent record's undistorted positions and averaged cell, or another structure in the parent's cell and group")
                    onActivated: index => {
                        currentIndex = Qt.binding(() => row.parentIndex);
                        if (!group.structure || index === row.parentIndex)
                            return;
                        const refusal = group.structure.setModeParent(row.modelData, group.parentStructure(index));
                        if (refusal !== "")
                            Session.reportRefusal(refusal);
                    }
                }
            }
        }
    }
}
