// SPDX-License-Identifier: BSD-3-Clause
// Pinned gui-components copy; the focused look (bold and the highlight colour) follows active focus alone, so a
// field Tab leaves drops both together (upstream colours it by `focus`, which stays true in another focus scope).
import QtQuick
import edi.app
import QtQuick.Templates as T
import QtQuick.Controls
import QtQuick.Controls.impl

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Animations as EaAnimations
import EasyApplication.Gui.Elements as EaElements

T.TextField {
    id: control

    property bool warned: false
    property bool selected: false
    property bool minored: false
    property bool enterFlash: false

    implicitWidth: implicitBackgroundWidth + leftInset + rightInset || Math.max(contentWidth, placeholder.implicitWidth) + leftPadding + rightPadding
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, contentHeight + topPadding + bottomPadding, placeholder.implicitHeight + topPadding + bottomPadding)

    selectByMouse: true
    // `hovered` is read by callers asking for a tooltip, so it must follow the pointer whatever the style default.
    hoverEnabled: true

    font.family: EaStyle.Fonts.fontFamily
    font.pixelSize: EaStyle.Sizes.fontPixelSize
    font.bold: control.activeFocus ? true : false

    // The text roles (ADR-0140): an editable value, and a value read but not written (disabled or read-only).
    color: enterFlash ? EaStyle.Colors.textEditable : warned ? EaStyle.Colors.red : !enabled || readOnly || minored ? EaStyle.Colors.textReadOnly : activeFocus || selected || mouseHoverHandler.hovered ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.textEditable
    Behavior on color {
        EaAnimations.ThemeChange {}
    }

    selectionColor: EaStyle.Colors.themeAccent
    Behavior on selectionColor {
        EaAnimations.ThemeChange {}
    }

    selectedTextColor: EaStyle.Colors.themeBackground
    Behavior on selectedTextColor {
        EaAnimations.ThemeChange {}
    }

    placeholderTextColor: EaStyle.Colors.textPlaceholder
    Behavior on placeholderTextColor {
        EaAnimations.ThemeChange {}
    }

    cursorDelegate: EaElements.CursorDelegate {}

    PlaceholderText {
        id: placeholder
        x: control.leftPadding
        y: control.topPadding
        width: control.width - (control.leftPadding + control.rightPadding)
        height: control.height - (control.topPadding + control.bottomPadding)
        text: control.placeholderText
        // The size of the typed text, in the placeholder grey (ADR-0140).
        font.family: control.font.family
        font.pixelSize: control.font.pixelSize
        color: control.placeholderTextColor
        verticalAlignment: control.verticalAlignment
        elide: Text.ElideRight
        renderType: control.renderType
        visible: !control.length && !control.preeditText && (!control.activeFocus || control.horizontalAlignment !== Qt.AlignHCenter)
    }

    background: Rectangle {
        color: 'transparent'
    }

    onAccepted: ApplicationInfo.finishUiEvent(0, undefined)

    // Visual feedback for the user that editing finish was accepted
    Timer {
        id: enterFlashTimer
        interval: 180
        onTriggered: control.enterFlash = false
    }

    //Mouse area to react on click events
    MouseArea {
        id: mouseArea
        anchors.fill: control
        cursorShape: undefined  // prevents changing the cursor
        hoverEnabled: false
        onPressed: mouse => mouse.accepted = false
    }

    // HoverHandler to react on hover events
    HoverHandler {
        id: mouseHoverHandler
        acceptedDevices: PointerDevice.AllDevices
        blocking: false
        cursorShape: Qt.IBeamCursor
    }
}
