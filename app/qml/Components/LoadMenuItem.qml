// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Animations as EaAnimations
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

// One entry of a Load menu: its icon and action, and in grey further right the formats or sources it takes. It
// answers the pointer as the app bar's tabs do: a pointing hand, and the icon and label turning to the accent
// colour over the hovered row (the owner, 2026-11-04). Any explanation is a tool tip, never text in the panel
// (the owner, 2026-11-03).
EaElements.MenuItem {
    id: item

    property string hint: ""
    property bool selectionIcon: false
    // The labels' column, one width for every item of a menu (its widest label, at least 7.5 em): a menu as wide as
    // its items' implicitWidth then shows every label and hint whole.
    property real labelWidth: EaStyle.Sizes.fontPixelSize * 7.5
    implicitWidth: leftPadding + rightPadding + EaStyle.Sizes.mediumIconPixelSize + labelWidth + 2 * EaStyle.Sizes.fontPixelSize * 0.5 + (item.hint !== "" ? hintMetrics.advanceWidth + EaStyle.Sizes.fontPixelSize * 0.75 : 0)
    // The label's own width, for a menu that sizes its label column to its widest label.
    readonly property real labelImplicitWidth: labelMetrics.advanceWidth
    // Hints at the right margin rather than after the labels.
    property bool hintRight: false
    TextMetrics {
        id: labelMetrics
        font: item.font
        text: item.text
    }
    TextMetrics {
        id: hintMetrics
        font.family: item.font.family
        font.pixelSize: EaStyle.Sizes.textMinorPixelSize
        text: item.hint
    }
    property string toolTip: ""
    ToolTip.text: toolTip

    readonly property color foreground: !item.enabled ? EaStyle.Colors.themeForegroundDisabled : item.hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.themeForeground

    Accessible.name: item.text
    Accessible.description: item.hint
    textFormat: Text.PlainText
    // Items of one section close together (the owner, 2026-11-04); LoadMenuHeader leaves the same gap above the first.
    topPadding: EaStyle.Sizes.fontPixelSize * 0.35
    bottomPadding: EaStyle.Sizes.fontPixelSize * 0.35
    contentItem: Row {
        spacing: EaStyle.Sizes.fontPixelSize * 0.5
        EaElements.Label {
            Accessible.ignored: true
            anchors.verticalCenter: parent.verticalCenter
            width: EaStyle.Sizes.mediumIconPixelSize
            horizontalAlignment: Text.AlignHCenter
            readonly property var resolvedIcon: EaStyle.Fonts.icon(item.fontIcon)
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            font.pixelSize: item.selectionIcon ? EaStyle.Sizes.smallIconPixelSize : EaStyle.Sizes.mediumIconPixelSize
            color: item.foreground
            Behavior on color {
                EaAnimations.ThemeChange {}
            }
            text: resolvedIcon.text
        }
        EaElements.Label {
            anchors.verticalCenter: parent.verticalCenter
            width: item.labelWidth
            elide: Text.ElideRight
            font: item.font
            color: item.foreground
            Behavior on color {
                EaAnimations.ThemeChange {}
            }
            text: item.text
        }
        EaElements.Label {
            Accessible.ignored: true
            anchors.verticalCenter: parent.verticalCenter
            width: Math.max(0, item.availableWidth - EaStyle.Sizes.mediumIconPixelSize - 2 * parent.spacing - item.labelWidth)
            leftPadding: EaStyle.Sizes.fontPixelSize * 0.75
            horizontalAlignment: item.hintRight ? Text.AlignRight : Text.AlignLeft
            elide: Text.ElideRight
            // In the hint role (ADR-0140).
            font.family: item.font.family
            font.pixelSize: EaStyle.Sizes.textMinorPixelSize
            color: EaStyle.Colors.textSecondary
            text: item.hint
        }
    }
    HoverHandler {
        enabled: item.enabled
        cursorShape: Qt.PointingHandCursor
    }
}
