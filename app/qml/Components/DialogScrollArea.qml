// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

// A dialog's content that scrolls where the window has no room for it. The bars stand beside the content, never over
// it: the dialog takes `fittedWidth` and `fittedHeight`, which hold them.
Flickable {
    id: area

    // The room the window leaves the content.
    property real roomWidth: 0
    property real roomHeight: 0
    readonly property real barRoom: Math.round(EaStyle.Sizes.fontPixelSize * 0.75)
    readonly property bool scrollsDown: contentHeight + (contentWidth > roomWidth ? barRoom : 0) > roomHeight
    readonly property bool scrollsAcross: contentWidth + (contentHeight > roomHeight ? barRoom : 0) > roomWidth
    readonly property real fittedWidth: Math.min(contentWidth + rightMargin, roomWidth)
    readonly property real fittedHeight: Math.min(contentHeight + bottomMargin, roomHeight)

    rightMargin: scrollsDown ? barRoom : 0
    bottomMargin: scrollsAcross ? barRoom : 0
    interactive: scrollsDown || scrollsAcross
    clip: interactive
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: EaElements.ScrollBar {
        policy: area.scrollsDown ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
    }
    ScrollBar.horizontal: EaElements.ScrollBar {
        policy: area.scrollsAcross ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
    }
}
