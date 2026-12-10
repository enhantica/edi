// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Components as EaComponents

import edi.app

// A table row's icon button: no background, its icon as far from the row's right edge as the row number is from the
// left one (the owner, 2026-12-07).
Item {
    id: cell

    property int horizontalAlignment: Text.AlignHCenter
    property alias fontIcon: button.fontIcon
    property string toolTip: ""
    signal clicked

    height: parent ? parent.height : 0

    EaComponents.ListViewButton {
        id: button
        anchors.right: parent.right
        anchors.rightMargin: -AppSizes.tableCellMargin
        background: Item {}
        ToolTip.text: cell.toolTip
        onClicked: cell.clicked()
    }
}
