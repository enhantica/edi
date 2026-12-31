// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

// A dialog's content that scrolls where the window has no room for it. The bars stand in the dialog's padding, beside the
// content and never over it.
Flickable {
    id: area

    // The room the window leaves the content.
    property real roomWidth: 0
    property real roomHeight: 0
    readonly property real fittedWidth: Math.min(contentWidth, roomWidth)
    readonly property real fittedHeight: Math.min(contentHeight, roomHeight)
    readonly property real barGap: Math.round(EaStyle.Sizes.fontPixelSize * 0.25)

    interactive: contentWidth > roomWidth || contentHeight > roomHeight
    clip: interactive
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: EaElements.ScrollBar {
        parent: area.parent
        x: area.x + area.width + area.barGap
        y: area.y
        height: area.height
        policy: area.contentHeight > area.roomHeight ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
    }
    ScrollBar.horizontal: EaElements.ScrollBar {
        parent: area.parent
        x: area.x
        y: area.y + area.height + area.barGap
        width: area.width
        policy: area.contentWidth > area.roomWidth ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
    }
}
