// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The Load ▾ button of an empty table cell, without a background (the owner, 2026-12-07): one component for the
// Datasets and the Instrument file cells. `clicked` gives the button, for a menu to open under it.
Item {
    id: cell

    property int horizontalAlignment: Text.AlignLeft
    property string text: qsTr("Load")
    property string toolTip: ""
    property string labelObjectName: ""
    property bool caretVisible: true
    // Without its text, where the column holds only the arrow: under the column's title, over the cell's whole width.
    property bool arrowOnly: false
    property int elide: Text.ElideNone
    readonly property real buttonWidth: button.implicitWidth
    signal clicked(Item anchor)
    function click() {
        button.click();
    }

    height: parent ? parent.height : EaStyle.Sizes.tableRowHeight

    EaElements.Button {
        id: button
        x: AppSizes.tableCellMargin
        anchors.verticalCenter: parent.verticalCenter
        height: parent.height * 0.85
        // Whole pixels, so the caret at its right edge is drawn sharp.
        width: cell.arrowOnly ? cell.width - 2 * x : cell.elide === Text.ElideNone ? Math.ceil(implicitWidth) : Math.max(0, Math.min(Math.ceil(implicitWidth), cell.width - 2 * x))
        enabled: cell.enabled
        text: cell.text
        background: Item {}
        leftPadding: 0
        rightPadding: cell.caretVisible ? caret.width + EaStyle.Sizes.fontPixelSize * 1.25 : 0
        contentItem: EaElements.Label {
            objectName: cell.labelObjectName
            font: button.font
            verticalAlignment: Text.AlignVCenter
            color: !button.enabled && caret.visible ? EaStyle.Colors.themeForegroundDisabled : button.hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
            elide: cell.elide
            text: button.text
        }
        EaElements.Label {
            id: caret
            visible: cell.caretVisible
            anchors.right: parent.right
            anchors.rightMargin: cell.arrowOnly ? parent.width - width : EaStyle.Sizes.fontPixelSize * 0.75
            anchors.verticalCenter: parent.verticalCenter
            // The combo box's caret: its glyph, size and colours (the owner, 2026-12-08).
            readonly property var resolvedIcon: EaStyle.Fonts.icon("fa-solid:caret-down")
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            font.pixelSize: EaStyle.Sizes.smallIconPixelSize
            color: !button.enabled ? EaStyle.Colors.themeForegroundDisabled : button.hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
            text: resolvedIcon.text
        }
        ToolTip.text: cell.toolTip
        onClicked: cell.clicked(button)
    }
}
