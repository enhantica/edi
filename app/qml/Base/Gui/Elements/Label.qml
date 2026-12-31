// SPDX-License-Identifier: BSD-3-Clause
// Pinned gui-components copy; upstream fades every change of a label's colour over a second, for a change of theme. A
// label that shows another item's colour in place (a table row reused for new data) turns that off here.
import QtQuick
import QtQuick.Templates as T

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Animations as EaAnimations

T.Label {
    id: control

    property bool selected: false
    // Whether a change of colour fades.
    property bool colourFades: true
    property color backgroundColor: "transparent"

    font.family: EaStyle.Fonts.fontFamily
    font.pixelSize: EaStyle.Sizes.fontPixelSize

    color: selected ? EaStyle.Colors.themeForegroundHovered : enabled ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
    Behavior on color {
        enabled: control.colourFades
        EaAnimations.ThemeChange {}
    }

    linkColor: hoveredLink ? EaStyle.Colors.linkHovered : EaStyle.Colors.link
    Behavior on linkColor {
        EaAnimations.ThemeChange {}
    }

    background: Rectangle {
        width: control.width
        height: control.height

        color: control.backgroundColor
        Behavior on color {
            EaAnimations.ThemeChange {}
        }
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.NoButton
        hoverEnabled: false
        cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : undefined
    }

    onLinkActivated: link => Qt.openUrlExternally(link)
}
