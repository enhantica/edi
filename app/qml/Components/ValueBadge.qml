// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The small square badge after a value a user constraint computes (grey, an equals sign) or a shared one (indigo, a
// link, as the dataset chip's), on every page that shows the value (edi ADR-0116): the value's last character, before
// its unit (the owner, 2026-12-08). Zero wide when neither.
Rectangle {
    id: badge

    property ParameterItem item: null
    readonly property bool constrained: item !== null && item.fitGroup === 3
    readonly property bool shared: item !== null && item.shared && !constrained
    readonly property bool shown: constrained || shared
    // The width the badge and its gap take after the value.
    readonly property real space: shown ? AppSizes.valueBadgeSpace : 0
    readonly property real size: AppSizes.valueBadgeSize
    readonly property real gap: AppSizes.valueBadgeSpace - AppSizes.valueBadgeSize
    readonly property color tone: constrained ? EaStyle.Colors.themeForegroundMinor : AppColors.shared
    readonly property var glyph: EaStyle.Fonts.icon(constrained ? "fa-solid:equals" : "fa-solid:link")

    // Placed inside `host` (a text field or a table cell): one pixel after its text, centred on the text's line inside the
    // box, never on a title above it. The host adds `space` to its right padding, so the value ends before the badge.
    property TextInput host: null
    // Where the host's text ends, from its laid-out width and alignment: bound properties, so the badge follows every
    // change of the text (a fit's new value) once it is laid out.
    readonly property real textEnd: {
        if (!host)
            return 0;
        const room = host.width - host.leftPadding - host.rightPadding;
        const align = host.effectiveHorizontalAlignment;
        if (align === Text.AlignRight)
            return host.width - host.rightPadding;
        if (align === Text.AlignHCenter)
            return host.leftPadding + (room + host.contentWidth) / 2;
        return host.leftPadding + Math.min(host.contentWidth, room);
    }
    x: host ? Math.min(host.width - size, Math.round(textEnd + gap)) : 0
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
