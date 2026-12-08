// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

// A light link with an icon before its text, as the popup windows' buttons are: Home's links and About's feedback
// link, laid out from the left. Its click runs the app's own action; only an http(s) address goes to the system's
// browser.
EaElements.Button {
    id: link

    contentItem: Row {
        spacing: EaStyle.Sizes.fontPixelSize * 0.5

        EaElements.Label {
            anchors.verticalCenter: parent.verticalCenter
            readonly property var resolvedIcon: EaStyle.Fonts.icon(link.fontIcon)
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            // A link's icon is Medium, as before the inline sizes were reduced (the owner, 2026-12-08).
            font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
            color: link.foregroundColor()
            text: resolvedIcon.text
        }
        EaElements.Label {
            anchors.verticalCenter: parent.verticalCenter
            font: link.font
            color: link.foregroundColor()
            text: link.text
        }
    }
}
