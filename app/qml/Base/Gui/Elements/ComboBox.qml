// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Controls.impl
import QtQuick.Controls.Material.impl
import QtQuick.Templates as T

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Animations as EaAnimations
import EasyApplication.Gui.Elements as EaElements

import edi.app

T.ComboBox {
    id: control

    property color borderColor: _borderColor()
    property color foregroundColor: _foregroundColor()
    property color backgroundColor: _backgroundColor()
    property color popupBackgroundColor: _popupBackgroundColor()

    property int textFormat: Text.RichText
    // Rich text is never elided, so a text without markup is drawn as plain text.
    function formatFor(text: string): int {
        return textFormat === Text.RichText && !/[<&]/.test(text) ? Text.PlainText : textFormat;
    }
    property int elide: Text.ElideMiddle
    // Whether the options are names whose index is drawn below the line (FactorText); the model keeps them plain.
    property bool indexed: false
    // The name an indexed option is drawn with, where that is not the option itself.
    property var nameOf: option => option

    property var contentItemLabel: contentItemLabel

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, implicitContentHeight + topPadding + bottomPadding, implicitIndicatorHeight + topPadding + bottomPadding)

    //topInset: EaStyle.Sizes.fontPixelSize * 0.5
    //bottomInset: EaStyle.Sizes.fontPixelSize * 0.5

    leftPadding: padding + (!control.mirrored || !indicator || !indicator.visible ? 0 : indicator.width + spacing)
    rightPadding: padding + (control.mirrored || !indicator || !indicator.visible ? 0 : indicator.width + spacing)

    font.family: EaStyle.Fonts.fontFamily
    font.pixelSize: EaStyle.Sizes.fontPixelSize

    property string toolTipWarning: ""
    property bool toolTipSelfExplanatory: false

    // The box's one tooltip, asked for from a hover handler, which reports hover on a disabled control too, and not
    // while its list is open.
    // Made only while it can show (edi: ADR-0102 R1; one per combo box, most never shown, was thousands of objects).
    Loader {
        id: toolTipLoader
        readonly property bool showsWarning: control.toolTipWarning !== ""
        active: toolTipHover.hovered && !control.popup.visible && (showsWarning || control.ToolTip.text !== "")
        // Recreate the popup to restart the delay when a refusal appears or clears under a stationary pointer (ADR-0076).
        sourceComponent: showsWarning ? warningToolTip : helpToolTip
    }
    component ComboToolTip: EaElements.ToolTip {
        parent: control
        requested: true
    }
    Component {
        id: warningToolTip
        ComboToolTip {
            text: control.toolTipWarning
            warning: true
        }
    }
    Component {
        id: helpToolTip
        ComboToolTip {
            text: control.ToolTip.text
            selfExplanatory: control.toolTipSelfExplanatory
        }
    }
    HoverHandler {
        id: toolTipHover
    }

    flat: true
    hoverEnabled: true
    editable: false

    //Mouse area to react on click events
    MouseArea {
        id: mouseArea
        anchors.fill: parent
        hoverEnabled: true
        onPressed: mouse => mouse.accepted = false
    }

    delegate: EaElements.MenuItem {
        id: delegate

        required property var model
        required property int index

        width: parent !== null ? parent.width : 0
        height: EaStyle.Sizes.comboBoxHeight

        font.family: control.font.family

        textFormat: control.formatFor(text)
        elide: control.elide

        text: (control.textRole ? (Array.isArray(control.model) ? delegate.model.modelData[control.textRole] : delegate.model[control.textRole]) : delegate.model.modelData).split('$TEXT_COLOR').join(EaStyle.Colors.themeForegroundMinor).split('$ICON_COLOR').join(EaStyle.Colors.isDarkPalette ? Qt.darker(EaStyle.Colors.themeForegroundMinor, 1.2) : Qt.lighter(EaStyle.Colors.themeForegroundMinor, 1.2)).split('$ICONS_FAMILY').join(EaStyle.Fonts.iconsFamily)

        ///Material.foreground: control.currentIndex === index ? parent.Material.accent : parent.Material.foreground

        highlighted: control.highlightedIndex === delegate.index
        hoverEnabled: control.hoverEnabled
    }

    indicator: Label {
        x: control.mirrored ? control.padding : control.width - width - control.rightPadding
        y: control.topPadding + (control.availableHeight - height) / 2

        text: "\uf0d7"

        font.family: EaStyle.Fonts.iconsFamily
        font.pixelSize: EaStyle.Sizes.smallIconPixelSize

        ///color: control.enabled ? control.Material.foreground : control.Material.hintTextColor
        color: control.foregroundColor
        Behavior on color {
            EaAnimations.ThemeChange {}
        }
    }

    contentItem: Label {
        id: contentItemLabel

        topPadding: EaStyle.Sizes.fontPixelSize * 0.5
        bottomPadding: EaStyle.Sizes.fontPixelSize * 0.5
        leftPadding: control.editable ? 2 : control.mirrored ? EaStyle.Sizes.fontPixelSize * 1.0 : EaStyle.Sizes.fontPixelSize * 0.75
        rightPadding: control.editable ? 2 : control.mirrored ? EaStyle.Sizes.fontPixelSize * 0.75 : EaStyle.Sizes.fontPixelSize * 1.0

        /////height: 20

        text: control.indexed ? FactorText.rich(control.nameOf(control.displayText)) : (control.editable ? control.editText : control.displayText).split('$TEXT_COLOR').join(EaStyle.Colors.themeForegroundMinor).split('$ICON_COLOR').join(EaStyle.Colors.isDarkPalette ? Qt.darker(EaStyle.Colors.themeForegroundMinor, 1.2) : Qt.lighter(EaStyle.Colors.themeForegroundMinor, 1.2)).split('$ICONS_FAMILY').join(EaStyle.Fonts.iconsFamily)

        enabled: control.editable
        ///autoScroll: control.editable
        ///readOnly: control.down
        ///inputMethodHints: control.inputMethodHints
        ///validator: control.validator

        font: control.font
        verticalAlignment: Text.AlignVCenter

        textFormat: control.indexed ? Text.RichText : control.formatFor(text)
        elide: control.elide

        ///selectionColor: control.Material.accentColor
        ///selectedTextColor: control.Material.primaryHighlightedTextColor

        ///color: control.enabled ? control.Material.foreground : control.Material.hintTextColor
        color: control.foregroundColor
        Behavior on color {
            EaAnimations.ThemeChange {}
        }

        ///cursorDelegate: CursorDelegate { }
    }

    background: Rectangle {
        implicitWidth: 120
        implicitHeight: EaStyle.Sizes.comboBoxHeight

        radius: control.flat ? 0 : 2

        ///color: !control.editable ? control.Material.dialogColor : "transparent"
        color: control.backgroundColor
        Behavior on color {
            EaAnimations.ThemeChange {}
        }

        border.color: control.borderColor
        Behavior on border.color {
            EaAnimations.ThemeChange {}
        }
    }

    popup: T.Popup {
        y: control.editable ? control.height - 5 : 0
        width: control.width
        height: Math.min(contentItem.implicitHeight, control._windowHeight() - topMargin - bottomMargin)
        transformOrigin: Item.Top
        topMargin: EaStyle.Sizes.fontPixelSize
        bottomMargin: EaStyle.Sizes.fontPixelSize

        // A list too long to open downwards moves up until it fits inside the window; one longer than the window
        // is as tall as the window allows and scrolls (the owner, 2026-11-29).
        onAboutToShow: {
            enabled = true;
            const wanted = control.editable ? control.height - 5 : 0;
            const top = control.mapToItem(null, 0, 0).y;
            const lowest = control._windowHeight() - bottomMargin - height - top;
            y = Math.max(Math.min(wanted, lowest), topMargin - top);
            // Above the dialog the box is in: Qt sees to it only while the box's tooltip is not open.
            z = AppState.popupLevel(control, T.Overlay.overlay);
        }
        // An option seen fading out takes no input. A list with the focus, as one with a search field has, returns it to the
        // box at once and not after the fade, unless the choice gave it to something else; one closed without a fade leaves
        // with its project (AppState.retirePopup).
        onAboutToHide: {
            enabled = false;
            if (focus && exit !== null && control._focusLeft())
                control.forceActiveFocus(Qt.PopupFocusReason);
        }
        onClosed: enabled = true

        enter: Transition {
            // grow_fade_in
            NumberAnimation {
                property: "scale"
                from: 0.9
                to: 1.0
                easing.type: Easing.OutQuint
                duration: 220
            }
            NumberAnimation {
                property: "opacity"
                from: 0.0
                to: 1.0
                easing.type: Easing.OutCubic
                duration: 150
            }
        }

        exit: Transition {
            // shrink_fade_out
            NumberAnimation {
                property: "scale"
                from: 1.0
                to: 0.9
                easing.type: Easing.OutQuint
                duration: 220
            }
            NumberAnimation {
                property: "opacity"
                from: 1.0
                to: 0.0
                easing.type: Easing.OutCubic
                duration: 150
            }
        }

        contentItem: ListView {
            id: listView

            clip: true
            implicitHeight: contentHeight
            model: control.delegateModel
            currentIndex: control.highlightedIndex
            highlightMoveDuration: 0

            T.ScrollIndicator.vertical: ScrollIndicator {}
        }

        background: Rectangle {
            radius: 2

            color: control.popupBackgroundColor
            Behavior on color {
                PropertyAnimation {
                    duration: EaStyle.Times.themeChange
                    alwaysRunToEnd: true
                    easing.type: Easing.OutQuint
                }
            }

            layer.enabled: control.enabled
            layer.effect: ElevationEffect {
                elevation: 8
            }
        }
    }

    // Logic

    // While its list fades out, a key acts as if the list had gone: it opens the list again, steps to another option or
    // finds one by its first letter.
    // Return, which would choose the marked option, does nothing until then.
    Keys.onPressed: event => keyWhileClosing(event)
    Keys.onReleased: event => keyWhileClosing(event)
    function keyWhileClosing(event: var): void {
        if (!popup.visible || popup.enabled)
            return;
        if ([Qt.Key_Return, Qt.Key_Enter, Qt.Key_Select].includes(event.key))
            event.accepted = true;
        else if (event.text > " " || [Qt.Key_Space, Qt.Key_Up, Qt.Key_Down, Qt.Key_Home, Qt.Key_End].includes(event.key))
            PopupRetirement.retire(popup);
    }

    // As in Menu: what the user goes to while the list closes keeps the focus.
    Connections {
        target: control.Window.window
        enabled: control.popup.visible && !control.popup.opened
        function onActiveFocusItemChanged(): void {
            if (control.Window.activeFocusItem?.parent)
                PopupRetirement.leaveFocus(control.popup);
        }
    }

    // No item in particular has the focus: it stands at one this box is in.
    function _focusLeft(): bool {
        const at = control.Window.activeFocusItem;
        for (let item = control.parent; item; item = item.parent) {
            if (item === at)
                return true;
        }
        return at === null;
    }

    function _windowHeight() {
        return control.Window.height;
    }

    function _popupBackgroundColor() {
        return EaStyle.Colors.dialogBackground;
    }

    function _backgroundColor() {
        if (!control.hovered)
            return EaStyle.Colors.appBarComboBoxBackground;
        if (control.pressed)
            return EaStyle.Colors.appBarComboBoxBackgroundPressed;
        return EaStyle.Colors.appBarComboBoxBackgroundHovered;
    }

    function _foregroundColor() {
        if (!control.enabled)
            return EaStyle.Colors.themeForegroundDisabled;
        if (mouseArea.containsMouse)
            return EaStyle.Colors.themeForegroundHovered;
        return EaStyle.Colors.themeForeground;
    }

    function _borderColor() {
        if (!control.enabled)
            return EaStyle.Colors.themeBackgroundDisabled;
        if (mouseArea.containsMouse)
            return EaStyle.Colors.themeForegroundHovered;
        return EaStyle.Colors.appBarComboBoxBorder;
    }
}

// https://forum.qt.io/topic/103394/using-subscripts-in-text-inside-combobox/5
