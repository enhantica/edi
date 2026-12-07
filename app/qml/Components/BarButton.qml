// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

// The likes and survey bars use Edi glyphs so their visible heights match. The bar supplies the spacing between items.
EaElements.Button {
    id: choice

    property string iconName: ""
    property color iconColor: foregroundColor()

    fontIcon: iconName === "" ? "" : "ed:" + iconName

    height: 32
    font.pixelSize: 14
    leftPadding: 0
    rightPadding: 0
    contentItem: Row {
        spacing: EaStyle.Sizes.fontPixelSize * 0.5

        EaElements.Label {
            anchors.verticalCenter: parent.verticalCenter
            visible: choice.fontIcon !== ""
            readonly property var resolvedIcon: EaStyle.Fonts.icon(choice.fontIcon)
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
            color: choice.iconColor
            text: resolvedIcon.text
        }
        EaElements.Label {
            anchors.verticalCenter: parent.verticalCenter
            font.pixelSize: 14
            color: choice.foregroundColor()
            text: choice.text
        }
    }
}
