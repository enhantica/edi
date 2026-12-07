// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Components as EaComponents

import edi.app

// A Mode-based structure's imported rotational modes. Their amplitudes are read-only.
Column {
    id: group

    property StructureViewModel structure: null

    spacing: AppSizes.groupContentSpacing

    DataTable {
        objectName: "rotationalModes.list"
        defaultInfoText: qsTr("No rotational mode")
        sourceModel: group.structure ? group.structure.rotationalModes : []

        columnKinds: ["index", "name", "value"]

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
            readonly property real amplitude: modelData.value.trim() ? Number(modelData.value) : NaN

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
            }
            NumberLabel {
                horizontalAlignment: Text.AlignRight
                objectName: `rotationalMode.value.${row.index}`
                number: isFinite(row.amplitude) ? NumberText.parameter(row.amplitude, 0, 5) : row.modelData.value
                full: row.modelData.value
            }
        }
    }
}
