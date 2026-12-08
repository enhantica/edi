// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Components as EaComponents

import edi.app

// The rotational modes an ISODISTORT file gave the structure, read-only: edi has no rigid-unit model for them to move,
// so the structure stays atom-based and they are listed as the file wrote them, each with its label and amplitude.
Column {
    id: group

    property StructureViewModel structure: null

    spacing: AppSizes.groupContentSpacing

    DataTable {
        objectName: "rotationalModes.list"
        defaultInfoText: qsTr("No rotational mode")
        sourceModel: group.structure ? group.structure.rotationalModes : null

        columnKinds: ["index", "name", "short"]

        header: EaComponents.ListViewHeader {
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignLeft
                uid: "iso_rotationalmode.label"
            }
            HeaderLabel {
                horizontalAlignment: Text.AlignRight
                uid: "iso_rotationalmode.value"
            }
        }

        delegate: TableRow {
            id: row

            required property string modeNumber
            required property string modeLabel
            required property string amplitudeText

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.modeNumber !== "" ? row.modeNumber : String(row.index + 1)
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `rotationalMode.label.${row.index}`
                text: IrrepLabels.safeName(row.modeLabel)
                ToolTip.text: qsTr("Listed as the file gives it: a rotational mode is not fitted")
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignRight
                objectName: `rotationalMode.value.${row.index}`
                text: row.amplitudeText
            }
        }
    }
}
