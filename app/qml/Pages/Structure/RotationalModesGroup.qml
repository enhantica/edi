// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Components as EaComponents

import edi.app

// A Mode-based structure's imported rotational modes, with their amplitudes held as the file wrote them.
Column {
    id: group

    property StructureViewModel structure: null

    spacing: AppSizes.groupContentSpacing

    DataTable {
        objectName: "rotationalModes.list"
        defaultInfoText: qsTr("No rotational mode")
        sourceModel: group.structure ? group.structure.rotationalModes : []

        columnKinds: ["index", "name", "value"]
        spreadColumns: [1, 2]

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

            required property var modelData

            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignHCenter
                marksCurrentRow: true
                text: row.index + 1
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                objectName: `rotationalMode.label.${row.index}`
                text: row.modelData.label
                ToolTip.text: qsTr("Listed as the file gives it: a rotational mode is not fitted")
                ToolTip.visible: hovered
                ToolTip.delay: 300
            }
            EaComponents.ListViewLabel {
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignRight
                objectName: `rotationalMode.value.${row.index}`
                text: row.modelData.value
            }
        }
    }
}
