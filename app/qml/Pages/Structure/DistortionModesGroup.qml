// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// One mode type of a Mode-based structure (edi ADR-0078): the species row frees or fixes every mode that moves a
// species (a row of the type x species grid, the cell for strain); then the modes grouped by irrep as the magnetic
// modes are, an irrep row with its direction and total amplitude, then each mode with its short name, the sites it
// moves and its amplitude, edited here or in the Parameters table. The full ISODISTORT name is the row's tooltip. The
// atoms follow the amplitudes, so their coordinates, occupancies or cell are not typed while the structure is
// Mode-based; the Mode types group turns a type back to atom-based.
Column {
    id: group

    property StructureViewModel structure: null
    property string modeType: "displacive"
    readonly property DistortionModeListModel modes: !structure ? null : modeType === "occupancy" ? structure.occupancyModes : modeType === "strain" ? structure.strainModes : structure.displaciveModes
    readonly property string uid: `iso_${modeType}mode.value`
    readonly property string units: modeType === "displacive" ? "Å" : ""
    // A refusal is reported as the Structures table reports its own (Session.reportRefusal), never as a line here.
    function report(refusal: string) {
        if (refusal !== "")
            Session.reportRefusal(refusal);
    }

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
                onToggled: group.report(group.modes.setSpeciesFree(modelData, checkState !== Qt.Unchecked))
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
            required property string kind
            required property string mode
            required property string fullName
            required property string irrep
            required property string direction
            required property string sites
            required property double amplitude
            required property double uncertainty
            required property bool free
            required property bool refinable
            required property int modeIndex

            readonly property bool irrepRow: kind === "irrep"

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                // Numbered in the order shown, as the magnetic modes are.
                text: row.irrepRow ? "" : row.index + 1
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `distortionMode.${group.modeType}.label.${row.index}`
                // An irrep row names the irrep and its direction; a mode its short name, indented under it.
                text: row.irrepRow ? `${IrrepLabels.display(row.irrep)} ${row.direction}` : ` ${row.mode}`
                font.bold: row.irrepRow
                ToolTip.text: row.irrepRow ? qsTr("The irrep and its order-parameter direction; the amplitude is the total over its modes") : row.fullName
                ToolTip.visible: hovered
                ToolTip.delay: 300
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: row.sites
            }
            // ISODISTORT's As: editing it moves the atoms (or the cell) through the mode; an irrep's total is read-only.
            DerivedCell {
                objectName: `distortionMode.${group.modeType}.amplitude.${row.index}`
                shownValue: Session.valueText(group.uid, row.amplitude, row.uncertainty)
                fullValue: String(row.amplitude)
                uncertainty: row.uncertainty > 0 ? String(row.uncertainty) : ""
                uid: group.uid
                derivedName: row.irrepRow ? qsTr("total amplitude") : Session.label(group.uid)
                derivedUnits: group.units
                editable: !row.irrepRow
                editText: String(row.amplitude)
                ToolTip.text: row.irrepRow ? qsTr("The root of the sum of the squared amplitudes of this irrep's modes") : qsTr("ISODISTORT's As%1: editing it moves the structure through the mode").arg(group.units !== "" ? qsTr(", in %1").arg(group.units) : "")
                onCommitted: number => group.report(group.modes.setAmplitude(row.modeIndex, number))
            }
            // The Parameters table's Free box, in the free value's green.
            EaComponents.ListViewCheckBox {
                objectName: `distortionMode.${group.modeType}.free.${row.index}`
                horizontalAlignment: Text.AlignHCenter
                color: EaStyle.Colors.green
                visible: !row.irrepRow
                checked: row.free
                enabled: row.refinable
                onToggled: {
                    group.report(group.modes.setFree(row.modeIndex, checked));
                    checked = Qt.binding(() => row.free);
                }
            }
        }
    }
}
