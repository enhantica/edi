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

    // Placed inside `host` (a text field or a table cell): just before its text, centred on the text's line inside the
    // box, never on a title above it. The host gives its text's width at its full font (`textWidth`) and adds `reserve`
    // to its left padding: room for the badge only when the text's own free space is too small, so the value keeps the
    // font and baseline of every other value.
    property Item host: null
    property real textWidth: 0
    // The alignment the host's text has when it fits: the reserve follows it, not the alignment the reserve may change.
    property int alignment: Text.AlignLeft
    readonly property real basePadding: host ? host.padding : 0
    readonly property real baseRoom: host ? host.width - basePadding - host.rightPadding : 0
    readonly property real freeBefore: alignment === Text.AlignRight ? baseRoom - textWidth : alignment === Text.AlignHCenter ? (baseRoom - textWidth) / 2 : 0
    readonly property real reserve: shown && basePadding + freeBefore < space ? space : 0
    // The host's first character's box, read again whenever the text moves (positionToRectangle does not track it).
    readonly property rect first: host ? (host.text, host.width, host.contentWidth, host.horizontalAlignment, host.font.pixelSize, host.leftPadding, host.positionToRectangle(0)) : Qt.rect(0, 0, 0, 0)
    x: Math.max(0, Math.round(first.x - space))
    y: host ? Math.round(host.topPadding + (host.height - host.topPadding - host.bottomPadding - height) / 2) : 0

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
