// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// What an s.u. cell or field shows where the data cannot give an s.u.: the program's warning icon alone, no word, where
// the number would end, and the reason on hover (the owner, 2026-12-24). It fills its host, so the whole cell answers
// the pointer.
Item {
    id: mark

    property string reason: ""
    property real rightPadding: 0

    anchors.fill: parent
    visible: reason !== ""

    Accessible.role: Accessible.StaticText
    Accessible.name: qsTr("No s.u.")
    Accessible.description: reason
    Accessible.ignored: !visible

    EaElements.Label {
        anchors.right: parent.right
        anchors.rightMargin: mark.rightPadding
        anchors.verticalCenter: parent.verticalCenter
        readonly property var resolvedIcon: EaStyle.Fonts.icon("ed:messages")
        font.family: resolvedIcon.family
        font.styleName: resolvedIcon.style
        font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
        color: EaStyle.Colors.orange
        text: resolvedIcon.text
        Accessible.ignored: true
    }
    HoverHandler {
        id: hover
    }
    // The icon says nothing alone, so its reason shows at every tooltip level, as data does. Made only while hovered: a
    // table has many cells.
    Loader {
        active: hover.hovered && mark.visible
        sourceComponent: EaElements.ToolTip {
            parent: mark
            text: mark.reason
            requested: true
            data: true
        }
    }
}
