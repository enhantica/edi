// SPDX-License-Identifier: BSD-3-Clause
// Pinned gui-components copy; its value and placeholder take the text roles (ADR-0140).
import QtQuick
import QtQuick.Templates as T
import QtQuick.Controls
import QtQuick.Controls.impl

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Animations as EaAnimations
import EasyApplication.Gui.Elements as EaElements

T.TextField {
    id: control

    property bool warned: false
    property bool enterFlash: false
    readonly property real implicitPlaceholderWidth: placeholder.implicitWidth

    implicitWidth: implicitBackgroundWidth + leftInset + rightInset || Math.max(contentWidth, implicitPlaceholderWidth) + leftPadding + rightPadding
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, contentHeight + topPadding + bottomPadding, placeholder.implicitHeight + topPadding + bottomPadding)

    padding: EaStyle.Sizes.fontPixelSize * 0.5 + 1
    topInset: 0
    bottomInset: 0

    verticalAlignment: TextInput.AlignVCenter
    horizontalAlignment: TextInput.AlignRight

    selectByMouse: true

    font.family: EaStyle.Fonts.fontFamily
    font.pixelSize: EaStyle.Sizes.fontPixelSize
    //font.bold: control.activeFocus ? true : false

    // A value shown in a disabled or read-only field is still read: the read-only role, not the disabled one.
    color: enterFlash ? EaStyle.Colors.textEditable : warned ? EaStyle.Colors.red : !enabled || readOnly ? EaStyle.Colors.textReadOnly : mouseHoverHandler.hovered || control.activeFocus ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.textEditable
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
        color: control.enabled && !control.readOnly && (control.activeFocus || control.hovered) ? EaStyle.Colors.appBarComboBoxBackgroundHovered : EaStyle.Colors.appBarComboBoxBackground
        Behavior on color {
            EaAnimations.ThemeChange {}
        }

        border.color: control.enabled && !control.readOnly && (control.activeFocus || control.hovered) ? EaStyle.Colors.themeForegroundHovered : EaStyle.Colors.appBarComboBoxBorder
        Behavior on border.color {
            EaAnimations.ThemeChange {}
        }
    }

    onAccepted: {
        control.enterFlash = true;
        enterFlashTimer.start();
    }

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

    // What the field would show with room, shown in its tooltip while `shortened` (a caller that shows its value
    // shorter sets both), and the self-explanatory flag a caller sets on the field.
    property string fullText: text
    property bool shortened: false
    property bool toolTipSelfExplanatory: false
    // A line about the value itself (a parameter's mark, spelled out), shown under the full text at every tooltip
    // level: data, as the full text is, never help.
    property string dataNote: ""

    // The field's one tooltip, asked for from the hover handler, which reports hover on a disabled field too: help
    // (ToolTip.text) and the full text. While `warned`, the warning of the caller that set it shows instead. Where the
    // tooltip level hides help, the full text, and the note, show alone and at once: they are data.
    EaElements.ToolTip {
        text: data ? (control.dataNote !== "" ? control.fullText + "\n" + control.dataNote : control.fullText) : EaGlobals.Vars.toolTipComposed(control.ToolTip.text, control.fullText, control.shortened)
        data: (control.shortened || control.dataNote !== "") && !EaGlobals.Vars.toolTipAllowed(control.toolTipSelfExplanatory, !control.enabled)
        requested: mouseHoverHandler.hovered && !control.warned
        selfExplanatory: control.toolTipSelfExplanatory
    }

    // HoverHandler to react on hover events
    HoverHandler {
        id: mouseHoverHandler
        acceptedDevices: PointerDevice.AllDevices
        blocking: false
        cursorShape: !control.enabled || control.readOnly ? Qt.ArrowCursor : Qt.IBeamCursor
        onHoveredChanged: {
            if (hovered) {
                //console.error(`${control} [TextInput.qml] hovered`)
            }
        }
    }
}
