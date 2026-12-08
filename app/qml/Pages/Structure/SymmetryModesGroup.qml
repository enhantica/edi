// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Components as EaComponents

import edi.app

// Magnetic modes grouped by irrep and direction. Editing an amplitude updates the derived moments (ADR-0078).
Column {
    id: group

    property StructureViewModel structure: null
    readonly property SymmetryModeListModel modes: structure ? structure.symmetryModes : null
    spacing: AppSizes.groupContentSpacing

    DataTable {
        objectName: "symmetryModes.list"
        defaultInfoText: group.modes && group.modes.refusal !== "" ? group.modes.refusal : qsTr("No symmetry mode")
        sourceModel: group.modes

        columnKinds: ["index", "name", "short", "short", "value"]
        columnTexts: ["",
            {
                role: "displayLabel",
                bold: true
            },
            "typeLabel", "site", ""]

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

            required property string kind
            required property string mode
            required property string fullName
            required property string displayLabel
            required property string typeLabel
            required property string site
            required property double amplitude
            required property double uncertainty

            readonly property bool irrepRow: kind === "irrep"

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `symmetryMode.name.${row.index}`
                text: row.displayLabel
                font.bold: row.irrepRow
                ToolTip.text: row.irrepRow ? qsTr("The irrep and its order-parameter direction; the amplitude is the total over its modes") : row.fullName
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `symmetryMode.type.${row.index}`
                text: row.typeLabel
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
                shownValue: NumberText.parameter(row.amplitude, row.uncertainty, 5)
                fullValue: NumberText.plainFull(row.amplitude)
                editText: NumberText.full(row.amplitude)
                uncertainty: row.uncertainty > 0 ? NumberText.error(row.uncertainty, 0, row.amplitude) : ""
                fittable: false
                uid: "iso_magneticmode.value"
                shortName: row.irrepRow ? "" : row.mode
                derivedName: row.irrepRow ? qsTr("total amplitude") : Session.label("iso_magneticmode.value")
                derivedUnits: "μB"
                editable: !row.irrepRow
                ToolTip.text: row.irrepRow ? qsTr("The root of the sum of the squared amplitudes of this irrep's modes") : qsTr("ISODISTORT's As, in Bohr magnetons: editing it sets the moments through the mode basis")
                onCommitted: number => group.modes.setAmplitude(row.index, number)
            }
        }
    }
}
