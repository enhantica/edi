// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

import edi.app

// `scattering_length` (edi ADR-0014, no upstream counterpart): the structure's custom neutron
// scattering lengths, editable, with append and remove.
Column {
    id: group

    property StructureViewModel structure: null
    readonly property ScatteringLengthListModel lengths: structure ? structure.scatteringLengths : null

    spacing: AppSizes.groupContentSpacing

    DataTable {
        objectName: "scatteringLengths.list"
        defaultInfoText: qsTr("No custom scattering lengths: the standard values are used.")
        sourceModel: group.lengths

        // Its columns by kind (the shared column model, DataTable.columnKinds; ADR-0103 decision 4).
        columnKinds: ["index", "short", "number", "control"]
        columnTexts: ["",
            {
                "role": "typeSymbol",
                "edited": true
            }
        ]
        // Widths from column types, not rows (ADR-0103 rule 4): an element or isotope, then its length.

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "scattering_length.type_symbol"
            }
            HeaderLabel {
                uid: "scattering_length.length_fm"
                withUnits: true
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
        }

        delegate: TableRow {
            id: row

            required property string typeSymbol
            required property real lengthFm

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            TextCell {
                editMember: row
                editModel: group.lengths
                editIndex: row.index
                objectName: `scatteringLength.typeSymbol.${row.index}`
                horizontalAlignment: Text.AlignLeft
                value: row.typeSymbol
                onCommitted: text => group.lengths.setTypeSymbol(row.index, text)
            }
            TextCell {
                editMember: row
                editModel: group.lengths
                editIndex: row.index
                horizontalAlignment: Text.AlignHCenter
                objectName: `scatteringLength.lengthFm.${row.index}`
                uid: "scattering_length.length_fm"
                value: row.lengthFm
                accepts: "number"
                onCommitted: text => group.lengths.setLengthFm(row.index, Number(text))
            }
            EaComponents.ListViewButton {
                horizontalAlignment: Text.AlignHCenter
                objectName: `scatteringLength.remove.${row.index}`
                fontIcon: "ed:fit-skipped-or-superseded"
                background: Item {}
                ToolTip.text: qsTr("Remove this scattering length")
                onClicked: Session.reportRefusal(group.lengths.remove(row.index))
            }
        }
    }

    EaElements.SideBarButton {
        objectName: "scatteringLengths.append"
        wide: true  // the row to itself, as the original's append actions fill theirs
        fontIcon: "ed:add-an-item"
        text: qsTr("Append a scattering length")
        onClicked: Session.reportRefusal(group.lengths.append())
    }
}
