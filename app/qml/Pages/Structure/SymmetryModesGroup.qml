// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// The structure's magnetic symmetry modes on Main (edi ADR-0078; the owner, 2026-11-30): grouped by irrep, an
// irrep row with its direction and the total amplitude of its modes, then each mode with its short name, type,
// site and amplitude. An amplitude is edited here and the moments follow through the basis; the moments table
// shows them derived meanwhile. The full ISODISTORT name is the row's tooltip. When the moments are Mode-based (Mode
// types), the amplitudes are fit parameters: the species row frees or fixes every mode on a species, and each mode has
// its Free box, as the distortion modes do.
Column {
    id: group

    property StructureViewModel structure: null
    readonly property SymmetryModeListModel modes: structure ? structure.symmetryModes : null
    function report(refusal: string) {
        if (refusal !== "")
            Session.reportRefusal(refusal);
    }

    spacing: AppSizes.groupContentSpacing

    Row {
        visible: group.modes !== null && group.modes.species.length > 0
        spacing: AppSizes.groupContentSpacing

        EaElements.Label {
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Fit modes moving")
        }
        Repeater {
            model: group.modes ? group.modes.species : []
            delegate: EaElements.CheckBox {
                required property string modelData
                required property int index

                objectName: `symmetryModes.species.${index}`
                text: modelData
                checkState: {
                    const species = group.modes ? group.modes.species : [];
                    const state = species.length > 0 ? group.modes.speciesFree(modelData) : 0;
                    return state === 2 ? Qt.Checked : state === 1 ? Qt.PartiallyChecked : Qt.Unchecked;
                }
                onToggled: group.report(group.modes.setSpeciesFree(modelData, checkState !== Qt.Unchecked))
                ToolTip.text: qsTr("Free or fix the amplitude of every magnetic mode on %1").arg(modelData)
            }
        }
    }

    DataTable {
        objectName: "symmetryModes.list"
        defaultInfoText: group.modes && group.modes.refusal !== "" ? group.modes.refusal : qsTr("No symmetry mode")
        sourceModel: group.modes

        columnKinds: ["index", "name", "short", "short", "name", "short", "control"]

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "iso_magneticmode.label"
            }
            EaComponents.ListViewLabel {
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Type")
            }
            EaComponents.ListViewLabel {
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Site")
            }
            EaComponents.ListViewLabel {
                horizontalAlignment: Text.AlignLeft
                text: qsTr("k support")
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: "iso_magneticmode.value"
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
            required property string site
            required property string k
            required property double amplitude
            required property double uncertainty
            required property int modeIndex
            required property bool free
            required property bool refinable

            readonly property bool irrepRow: kind === "irrep"

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.irrepRow ? "" : row.index + 1
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `symmetryMode.name.${row.index}`
                // An irrep row names the irrep and its direction; a mode its short name, indented under it.
                text: row.irrepRow ? `${IrrepLabels.display(row.irrep)} ${row.direction}` : ` ${IrrepLabels.safeName(row.mode)}`
                font.bold: row.irrepRow
                ToolTip.text: row.irrepRow ? qsTr("The irrep and its order-parameter direction; the amplitude is the total over its modes") : IrrepLabels.safeName(row.fullName)
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `symmetryMode.type.${row.index}`
                text: row.irrepRow ? "" : qsTr("magnetic")
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                text: row.irrepRow ? "" : row.site
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `symmetryMode.k.${row.index}`
                text: row.irrepRow ? "" : row.k
                ToolTip.text: text
            }
            // The amplitude by its item's display format with the s.u. the moments carry; a mode's is edited here,
            // an irrep's total is read-only.
            DerivedCell {
                objectName: `symmetryMode.amplitude.${row.index}`
                shownValue: Session.valueText("iso_magneticmode.value", row.amplitude, row.uncertainty)
                fullValue: String(row.amplitude)
                uncertainty: row.uncertainty > 0 ? String(row.uncertainty) : ""
                uid: "iso_magneticmode.value"
                derivedName: row.irrepRow ? qsTr("total amplitude") : Session.label("iso_magneticmode.value")
                derivedUnits: "μB"
                editable: !row.irrepRow
                editText: String(row.amplitude)
                ToolTip.text: row.irrepRow ? qsTr("The root of the sum of the squared amplitudes of this irrep's modes") : qsTr("ISODISTORT's As, in Bohr magnetons: editing it sets the moments through the mode basis")
                onCommitted: number => group.modes.setAmplitude(row.index, number)
            }
            // The Parameters table's Free box, in the free value's green; only a Mode-based amplitude is fitted.
            EaComponents.ListViewCheckBox {
                objectName: `symmetryMode.free.${row.index}`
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
