// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Templates as T

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import EasyApplication.Gui.Components as EaComponents

// A table cell's file with a caret, the whole of it opening the cell's menu ("d20.edi ▾", the owner, 2026-12-04; edi
// ADR-0129): the name as the cell's label shows it, cut in its middle so its number and extension show, then the
// caret the Load data… button draws.
T.AbstractButton {
    id: control

    property string file: ""
    // The most the name and its caret may take.
    property real maxWidth: implicitWidth

    hoverEnabled: true
    padding: 0
    implicitWidth: row.implicitWidth
    implicitHeight: EaStyle.Sizes.tableRowHeight
    width: Math.min(implicitWidth, maxWidth)
    background: null

    contentItem: Row {
        id: row
        spacing: EaStyle.Sizes.fontPixelSize * 0.5

        EaComponents.ListViewLabel {
            id: name
            width: Math.min(implicitWidth, control.maxWidth - caret.width - row.spacing)
            height: control.height
            horizontalAlignment: Text.AlignLeft
            elide: Text.ElideMiddle
            color: control.enabled ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
            text: control.file
        }
        EaElements.Label {
            id: caret
            anchors.verticalCenter: parent.verticalCenter
            readonly property var resolvedIcon: EaStyle.Fonts.icon("fa-solid:caret-down")
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            font.pixelSize: EaStyle.Sizes.smallIconPixelSize
            color: !control.enabled ? EaStyle.Colors.themeForegroundDisabled : control.hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground
            text: resolvedIcon.text
        }
    }
    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
    // The whole name of a cut-short one is data, shown at every tooltip level.
    EaElements.ToolTip {
        text: control.file
        requested: control.hovered && name.truncated
        data: true
    }
}
