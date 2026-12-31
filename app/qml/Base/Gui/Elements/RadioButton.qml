// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Animations as EaAnimations

T.RadioButton {
    id: control

    property color color: EaStyle.Colors.themeForeground
    // One line, cut where it is too long; Text.Wrap shows it whole over several.
    property int wrapMode: Text.NoWrap
    // What its look follows; a menu's row sets it, as `enabled` is false in a closing menu too.
    property bool allowed: enabled

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, implicitContentHeight + topPadding + bottomPadding, implicitIndicatorHeight + topPadding + bottomPadding)

    spacing: EaStyle.Sizes.fontPixelSize * 0.5
    padding: EaStyle.Sizes.fontPixelSize * 0.5
    verticalPadding: padding + EaStyle.Sizes.fontPixelSize * 0.5

    indicator: Rectangle {
        id: ring

        // On whole pixels, so the ring and its dot are drawn round and share one centre.
        x: Math.round(control.text ? (control.mirrored ? control.width - width - control.rightPadding : control.leftPadding) : control.leftPadding + (control.availableWidth - width) / 2)
        y: Math.round(control.topPadding + (control.availableHeight - height) / 2)
        implicitWidth: Math.round(EaStyle.Sizes.fontPixelSize)
        implicitHeight: implicitWidth
        radius: width / 2
        border.width: 0.1 * EaStyle.Sizes.fontPixelSize
        color: "transparent"
        border.color: !control.allowed ? EaStyle.Colors.themeForegroundDisabled : control.checked || hover.hovered ? EaStyle.Colors.themeForegroundHovered : control.color
        Behavior on border.color {
            EaAnimations.ThemeChange {}
        }

        // The hover and press halo, for an enabled choice only.
        Rectangle {
            anchors.centerIn: parent
            implicitWidth: EaStyle.Sizes.touchSize
            implicitHeight: EaStyle.Sizes.touchSize
            radius: height * 0.5
            visible: control.allowed
            color: hover.hovered ? (control.down ? EaStyle.Colors.appBarButtonBackgroundPressed : EaStyle.Colors.appBarButtonBackgroundHovered) : EaStyle.Colors.appBarButtonBackground
        }
        // The chosen dot: half the ring, with the same whole number of pixels on each side.
        Rectangle {
            readonly property int inset: Math.round(ring.width / 4)
            x: inset
            y: inset
            width: ring.width - 2 * inset
            height: width
            radius: width / 2
            visible: control.checked || control.down
            color: ring.border.color
        }
    }

    contentItem: Text {
        leftPadding: control.indicator && !control.mirrored ? control.indicator.width + control.spacing - EaStyle.Sizes.fontPixelSize * 0.2 : 0
        rightPadding: control.indicator && control.mirrored ? control.indicator.width + control.spacing : 0
        text: control.text
        font: control.font
        wrapMode: control.wrapMode
        elide: control.wrapMode === Text.NoWrap ? Text.ElideRight : Text.ElideNone
        verticalAlignment: Text.AlignVCenter
        color: control.allowed ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
        Behavior on color {
            EaAnimations.ThemeChange {}
        }
    }

    HoverHandler {
        id: hover
        blocking: false
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
    }
}
