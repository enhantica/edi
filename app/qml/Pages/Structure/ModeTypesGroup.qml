// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Components as EaComponents

import edi.app

// How each mode type describes a structure with a parent record (edi ADR-0078), as a table like the Structures one: a
// numbered row per type, its Description a dropdown cell (choosing the other value converts; the values do not change
// either way) and, for a Mode-based row, the parent it was decomposed from in a dropdown cell (choosing another
// decomposes from it). What converting does and where the parent comes from are the cells' tooltips.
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
    readonly property var parents: {
        const out = [parentRecord];
        const count = project ? project.structures.count : 0;
        for (let i = 0; i < count; ++i) {
            const other = project.structureAt(i);
            if (other && other !== structure)
                out.push(other.name);
        }
        return out;
    }
    function parentStructure(index: int): StructureViewModel {
        return index > 0 ? group.project.structureAt(group.project.structureIndex(group.parents[index])) : null;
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
        columnKinds: ["index", "text", selectorWidth(group.descriptions), selectorWidth(group.parents)]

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
            readonly property string parentName: modeBased ? group.structure.modeParent(modelData) : ""
            readonly property int parentIndex: parentName === "" ? 0 : Math.max(0, group.parents.indexOf(parentName))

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
            // Choosing the other value converts: Mode-based decomposes the structure from its parent record into the
            // type's modes and amplitudes, Atom-based drops the modes and keeps the values they give.
            ComboCell {
                SearchableComboBox {
                    objectName: `modeTypes.${row.modelData}.description`
                    horizontalAlignment: Text.AlignLeft
                    inTable: true
                    anchors.verticalCenter: parent.verticalCenter
                    model: group.descriptions
                    currentIndex: row.modeBased ? 1 : 0
                    ToolTip.text: row.modeBased ? qsTr("Described by the parent's %1 modes and their amplitudes; Atom-based drops the modes and keeps the values they give").arg(row.modelData) : qsTr("Described by its atoms; Mode-based decomposes it from its parent record into the parent's %1 modes, keeping its values").arg(row.modelData)
                    onActivated: index => {
                        currentIndex = Qt.binding(() => row.modeBased ? 1 : 0);
                        if (!group.structure || (index === 1) === row.modeBased)
                            return;
                        const refusal = group.structure.setModeBased(row.modelData, index === 1, null);
                        if (refusal !== "")
                            Session.reportRefusal(refusal);
                    }
                }
            }
            // Only a Mode-based row has a parent: choosing another structure (in the parent's cell and group)
            // decomposes the type from it instead. A magnetic family's reference is no moment, so it has none.
            ComboCell {
                SearchableComboBox {
                    objectName: `modeTypes.${row.modelData}.parent`
                    visible: row.modeBased && row.modelData !== "magnetic"
                    horizontalAlignment: Text.AlignLeft
                    inTable: true
                    anchors.verticalCenter: parent.verticalCenter
                    model: group.parents
                    currentIndex: row.parentIndex
                    ToolTip.text: qsTr("The reference the amplitudes are measured from: the parent record's undistorted positions and averaged cell, or another structure in the parent's cell and group")
                    onActivated: index => {
                        currentIndex = Qt.binding(() => row.parentIndex);
                        if (!group.structure || index === row.parentIndex)
                            return;
                        let refusal = group.structure.setModeBased(row.modelData, false, null);
                        if (refusal === "")
                            refusal = group.structure.setModeBased(row.modelData, true, group.parentStructure(index));
                        if (refusal !== "")
                            Session.reportRefusal(refusal);
                    }
                }
            }
        }
    }
}
