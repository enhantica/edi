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
// site and amplitude. An amplitude is edited here and the moments follow through the basis (the moments own the
// value, crysta ADR-0140); the moments table shows them derived meanwhile. The full ISODISTORT name is the row's
// tooltip. Fitting by amplitude is a later task.
Column {
    id: group

    property StructureViewModel structure: null
    readonly property SymmetryModeListModel modes: structure ? structure.symmetryModes : null

    spacing: AppSizes.groupContentSpacing

    DataTable {
        objectName: "symmetryModes.list"
        defaultInfoText: group.modes && group.modes.refusal !== "" ? group.modes.refusal : qsTr("No symmetry mode")
        sourceModel: group.modes

        columnKinds: ["index", "name", "short", "short", "short"]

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
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: "iso_magneticmode.value"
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
            required property double amplitude
            required property double uncertainty
            required property int modeIndex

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
                text: row.irrepRow ? `${IrrepLabels.display(row.irrep)} ${row.direction}` : ` ${row.mode}`
                font.bold: row.irrepRow
                ToolTip.text: row.irrepRow ? qsTr("The irrep and its order-parameter direction; the amplitude is the total over its modes") : row.fullName
                ToolTip.visible: hovered
                ToolTip.delay: 300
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
            // The amplitude by its item's display format with the s.u. the moments carry; a mode's is edited here,
            // an irrep's total is read-only.
            DerivedCell {
                objectName: `symmetryMode.amplitude.${row.index}`
                shownValue: Session.valueText("iso_magneticmode.value", row.amplitude, row.uncertainty)
                fullValue: String(row.amplitude)
                uncertainty: row.uncertainty > 0 ? String(row.uncertainty) : ""
                uid: "iso_magneticmode.value"
                derivedName: row.irrepRow ? qsTr("total amplitude") : qsTr("amplitude")
                derivedUnits: "μB"
                editable: !row.irrepRow
                editText: String(row.amplitude)
                ToolTip.text: row.irrepRow ? qsTr("The root of the sum of the squared amplitudes of this irrep's modes") : qsTr("ISODISTORT's As, in Bohr magnetons: editing it sets the moments through the mode basis")
                onCommitted: number => group.modes.setAmplitude(row.index, number)
            }
        }
    }
}
