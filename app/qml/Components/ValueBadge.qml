// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The small square badge before a value a user constraint computes (grey, an equals sign) or a shared one (indigo, a
// link, as the dataset chip's), on every page that shows the value (edi ADR-0116). Zero wide when neither.
Rectangle {
    id: badge

    property ParameterItem item: null
    readonly property bool constrained: item !== null && item.fitGroup === 3
    readonly property bool shared: item !== null && item.shared && !constrained
    readonly property bool shown: constrained || shared
    // The width the badge and its gap take before the value.
    readonly property real space: shown ? size + gap : 0
    readonly property real size: Math.round(EaStyle.Sizes.fontPixelSize * 1.1)
    readonly property real gap: Math.round(EaStyle.Sizes.fontPixelSize * 0.3)
    readonly property color tone: constrained ? EaStyle.Colors.themeForegroundMinor : AppColors.shared
    readonly property var glyph: EaStyle.Fonts.icon(constrained ? "fa-solid:equals" : "fa-solid:link")

    objectName: shown ? (constrained ? "valueBadge.constrained" : "valueBadge.shared") : ""
    visible: shown
    width: size
    height: size
    radius: Math.round(size * 0.22)
    color: Qt.rgba(tone.r, tone.g, tone.b, 0.12)
    border.color: Qt.rgba(tone.r, tone.g, tone.b, 0.55)
    border.width: EaStyle.Sizes.borderThickness

    Text {
        anchors.centerIn: parent
        font.family: badge.glyph.family
        font.styleName: badge.glyph.style
        font.pixelSize: Math.round(badge.size * 0.6)
        color: badge.tone
        text: badge.glyph.text
    }

    HoverHandler {
        id: hover
    }
    EaElements.ToolTip {
        visible: hover.hovered
        text: badge.constrained ? qsTr("Computed by a constraint") : badge.item !== null && badge.item.shareCount > 1 ? qsTr("Shared: one value for %n parameters", "", badge.item.shareCount) : qsTr("Shared")
    }
}
