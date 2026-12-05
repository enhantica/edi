// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// One mode type of a Mode-based structure (edi ADR-0078): the species row frees or fixes every mode that moves a
// species (a row of the type x species grid, the cell for strain); then one row per mode with its ISODISTORT label,
// the sites it moves and its amplitude, edited here or in the Parameters table. The atoms follow the amplitudes, so
// their coordinates, occupancies or cell are not typed while the structure is Mode-based. Atom-based drops the modes
// and keeps the values they give.
Column {
    id: group

    property StructureViewModel structure: null
    property string modeType: "displacive"
    readonly property DistortionModeListModel modes: !structure ? null : modeType === "occupancy" ? structure.occupancyModes : modeType === "strain" ? structure.strainModes : structure.displaciveModes
    readonly property string uid: `iso_${modeType}mode.value`
    readonly property string units: modeType === "displacive" ? "Å" : ""
    property string refusal: ""

    spacing: AppSizes.groupContentSpacing

    Row {
        spacing: AppSizes.groupContentSpacing

        EaElements.Label {
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Fit modes moving")
        }
        Repeater {
            model: group.modes ? group.modes.species : []
            delegate: EaElements.CheckBox {
                id: speciesBox

                required property string modelData
                required property int index

                objectName: `distortionModes.${group.modeType}.species.${index}`
                text: modelData
                // Partly checked when only some of the species' modes are free; read again at every publish, which
                // gives the species again.
                checkState: {
                    const species = group.modes ? group.modes.species : [];
                    const state = species.length > 0 ? group.modes.speciesFree(modelData) : 0;
                    return state === 2 ? Qt.Checked : state === 1 ? Qt.PartiallyChecked : Qt.Unchecked;
                }
                onToggled: group.refusal = group.modes.setSpeciesFree(modelData, checkState !== Qt.Unchecked)
                ToolTip.text: qsTr("Free or fix the amplitude of every %1 mode that moves %2").arg(group.modeType).arg(modelData)
                ToolTip.visible: hovered
                ToolTip.delay: 300
            }
        }
    }

    DataTable {
        objectName: `distortionModes.${group.modeType}.list`
        defaultInfoText: qsTr("No mode")
        sourceModel: group.modes

        columnKinds: ["index", "name", "short", "value", "control"]

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            EaComponents.ListViewLabel {
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Mode")
            }
            EaComponents.ListViewLabel {
                horizontalAlignment: Text.AlignLeft
                text: group.modeType === "strain" ? "" : qsTr("Sites")
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: group.uid
            }
            EaComponents.ListViewLabel {
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Free")
            }
        }

        delegate: TableRow {
            id: row

            required property var model
            required property string label
            required property string sites
            required property double amplitude
            required property double uncertainty
            required property bool free
            required property bool refinable

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `distortionMode.${group.modeType}.label.${row.index}`
                text: row.label
                ToolTip.text: row.label
                ToolTip.visible: hovered
                ToolTip.delay: 300
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: row.sites
            }
            // ISODISTORT's As: editing it moves the atoms (or the cell) through the mode.
            DerivedCell {
                objectName: `distortionMode.${group.modeType}.amplitude.${row.index}`
                shownValue: Session.valueText(group.uid, row.amplitude, row.uncertainty)
                fullValue: String(row.amplitude)
                uncertainty: row.uncertainty > 0 ? String(row.uncertainty) : ""
                uid: group.uid
                derivedName: Session.label(group.uid)
                derivedUnits: group.units
                editable: true
                editText: String(row.amplitude)
                ToolTip.text: qsTr("ISODISTORT's As%1: editing it moves the structure through the mode").arg(group.units !== "" ? qsTr(", in %1").arg(group.units) : "")
                onCommitted: number => group.refusal = group.modes.setAmplitude(row.index, number)
            }
            EaElements.CheckBox {
                objectName: `distortionMode.${group.modeType}.free.${row.index}`
                checked: row.free
                enabled: row.refinable
                onToggled: group.refusal = group.modes.setFree(row.index, checked)
            }
        }
    }

    Row {
        spacing: AppSizes.groupContentSpacing

        EaElements.Button {
            objectName: `distortionModes.${group.modeType}.atomBased`
            text: qsTr("Atom-based")
            ToolTip.text: qsTr("Drop the %1 modes: the structure keeps the values they give, as plain atom parameters").arg(group.modeType)
            ToolTip.visible: hovered
            ToolTip.delay: 300
            onClicked: group.refusal = group.structure.setModeBased(group.modeType, false, null)
        }
        EaElements.Label {
            anchors.verticalCenter: parent.verticalCenter
            visible: group.refusal !== ""
            text: group.refusal
            color: EaStyle.Colors.red
        }
    }
}
