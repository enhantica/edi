// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The Load… ▾ button of an empty table cell, without a background (the owner, 2026-12-07): one component for the
// Datasets and the Resolution cells. `clicked` gives the button, for a menu to open under it.
Item {
    id: cell

    property int horizontalAlignment: Text.AlignLeft
    property string text: qsTr("Load…")
    property string toolTip: ""
    readonly property real buttonWidth: button.implicitWidth
    signal clicked(Item anchor)

    height: parent ? parent.height : EaStyle.Sizes.tableRowHeight

    EaElements.Button {
        id: button
        x: AppSizes.tableCellMargin
        anchors.verticalCenter: parent.verticalCenter
        height: parent.height * 0.85
        enabled: cell.enabled
        text: cell.text
        background: Item {}
        leftPadding: 0
        rightPadding: caret.width + EaStyle.Sizes.fontPixelSize * 1.25
        EaElements.Label {
            id: caret
            anchors.right: parent.right
            anchors.rightMargin: EaStyle.Sizes.fontPixelSize * 0.75
            anchors.verticalCenter: parent.verticalCenter
            readonly property var resolvedIcon: EaStyle.Fonts.icon("fa-solid:caret-down")
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            font.pixelSize: EaStyle.Sizes.smallIconPixelSize
            color: button.enabled ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
            text: resolvedIcon.text
        }
        ToolTip.text: cell.toolTip
        onClicked: cell.clicked(button)
    }
}
