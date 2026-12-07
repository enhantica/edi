// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// One tag as the Examples and Tutorials lists draw it: its icon, if any, and its label in the tag's colour on a light
// tint of it, slightly rounded; outlined in that colour instead when it is not its family's default option (the owner,
// 2026-12-07). The online sources' kinds use it too.
Rectangle {
    id: chip

    property string label: ""
    property string icon: ""
    property color ink: EaStyle.Colors.themeForeground
    property bool outlined: false

    radius: 3
    // Opaque, so a hovered or current row under the chip keeps its text's contrast: white in light, a dark grey in dark,
    // each tone then at least 4.9:1 against its text.
    readonly property color base: EaStyle.Colors.isDarkPalette ? "#262626" : "#ffffff"
    color: outlined ? base : Qt.tint(base, Qt.rgba(ink.r, ink.g, ink.b, 0.10))
    border.width: outlined ? 1 : 0
    border.color: ink
    width: content.implicitWidth + 2 * AppSizes.fieldSpacing
    height: EaStyle.Sizes.fontPixelSize * 1.65

    Row {
        id: content

        anchors.centerIn: parent
        spacing: AppSizes.fieldSpacing / 2

        EaElements.Label {
            readonly property var resolvedIcon: EaStyle.Fonts.icon(chip.icon)
            visible: text !== ""
            anchors.verticalCenter: parent.verticalCenter
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            font.pixelSize: EaStyle.Sizes.smallIconPixelSize
            color: chip.ink
            text: resolvedIcon.text
        }
        EaElements.Label {
            anchors.verticalCenter: parent.verticalCenter
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: EaStyle.Sizes.fontPixelSize * 0.9
            color: chip.ink
            text: chip.label
        }
    }
}
