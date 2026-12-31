// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Animations as EaAnimations
import EasyApplication.Gui.Elements as EaElements

import edi.app

// One item of the status bar's fit area, as the bar's other items look (StatusBarItem: an icon, the key while the bar
// has room for every key, the value; the owner, 2026-10-13), its value's digits in fixed-width cells (DigitText). A
// framed item is a button: the fit status and the status bar's fit buttons (the owner, 2026-10-26), with one padding
// and its icon and word centred in the frame.
Control {
    id: control

    property string keyIcon: ""
    property string keyText: ""
    property string valueText: ""
    property color iconColor: EaStyle.Colors.statusBarIconForeground
    property color valueColor: EaStyle.Colors.themeForeground
    // The key is shown only while every item of the bar fits with its key (StatusBar.keysFit).
    property bool showKey: true
    property bool clickable: false
    // What a click does now, when that can change: a tap acts only when it is still what was pressed.
    property string operation: ""
    // A framed item shows its frame all the time, as a button: `frameColor`, and `frameHoverColor` while a clickable one
    // is hovered. With `tintsOnHover` its icon and word turn the accent on hover instead. An `outlined` frame has a 1 px
    // `frameBorderColor` border outside its body, so every button's body is `frameHeight` tall (the owner, 2026-10-26).
    property bool framed: false
    property color frameColor: AppColors.statusButtonBackground
    property color frameHoverColor: frameColor
    property color frameBorderColor: AppColors.statusButtonBorder
    property color focusBorderColor: EaStyle.Colors.themeAccent
    property bool tintsOnHover: true
    property bool emphasizePressAndFocus: false
    property bool outlined: true
    readonly property bool hoverTinted: framed && tintsOnHover && clickable && hover.hovered
    // A framed item's word, which one that `dropsWord` gives up while the bar is short of room (`showWord` false),
    // before the Fit button gives up its own (the owner, 2026-10-26).
    property bool showWord: true
    property bool dropsWord: false
    property bool shown: valueText !== ""
    // The room a changing value keeps (the owner, 2026-12-10): as wide as `reservedText` and as the widest value shown
    // since `holdKey` last changed, so a count, time or χ² that gains a digit moves nothing to its left.
    // Only while `holding` (a fit or scan runs): an item keeps no room otherwise, so once a run ends every item is one
    // status spacing from the next, as the bar's other items are (the owner, 2026-12-20).
    property string reservedText: ""
    property int holdKey: 0
    property real heldWidth: 0
    property bool holding: false
    readonly property real valueSlot: holding ? Math.max(value.implicitWidth, reserve.implicitWidth, heldWidth) : value.implicitWidth
    onHoldKeyChanged: heldWidth = value.implicitWidth
    onHoldingChanged: heldWidth = value.implicitWidth
    // The hover frame's height, which the fit's progress bar shares (the owner, 2026-10-13): two font sizes, so a
    // framed item that shows its icon alone is a circle (the owner, 2026-10-26).
    property real frameHeight: Math.round(font.pixelSize * 2)
    // Compact controls in the status bar and tutorial use the small icon tier.
    property bool smallIcon: false
    property int iconPixelSize: smallIcon ? EaStyle.Sizes.smallIconPixelSize : EaStyle.Sizes.mediumIconPixelSize
    readonly property bool wordShown: framed && (showWord || !dropsWord)
    readonly property bool iconOnly: framed && !wordShown
    // A framed item's padding before its icon and after its word.
    readonly property real sidePadding: Math.round(font.pixelSize * 0.5)
    readonly property real afterWordPadding: Math.round(font.pixelSize * 0.65)
    // The item's width with its key shown, whether or not it is, and with its icon and value only: what the bar
    // measures. A framed item has no key; its word goes in the compact width unless it drops it, when it is a circle.
    readonly property real framedIconWidth: keyIcon === "" ? 0 : iconLabel.implicitWidth + contentRow.spacing
    // The padding before a framed item's icon: the Fit button's is wider (the owner, 2026-11-16).
    property real iconLeftPadding: sidePadding
    readonly property real framedLeftPadding: keyIcon === "" ? afterWordPadding : iconLeftPadding
    // The room a value keeps and does not use goes before the icon, so icon and value are always one status spacing
    // apart (the owner, 2026-12-11).
    readonly property real unusedRoom: !framed && keyIcon !== "" ? valueSlot - value.implicitWidth : 0
    readonly property real valueWidth: framed ? word.implicitWidth : valueSlot - unusedRoom
    readonly property real labelledWidth: !framed && keyText === "" ? compactWidth : framed ? framedIconWidth + word.implicitWidth + framedLeftPadding + afterWordPadding : iconLabel.implicitWidth + keyLabel.implicitWidth + valueWidth + 2 * contentRow.spacing + leftPadding + rightPadding
    readonly property real compactWidth: !framed ? iconLabel.implicitWidth + valueWidth + contentRow.spacing + leftPadding + rightPadding : dropsWord ? frameHeight : framedIconWidth + valueWidth + framedLeftPadding + afterWordPadding
    signal clicked

    // Accessibility follows effective availability without disabling hover/tooltips.
    readonly property bool accessibleAction: clickable && visible && enabled
    Accessible.role: accessibleAction ? Accessible.Button : Accessible.NoRole
    Accessible.name: accessibleAction ? valueText : ""
    Accessible.description: accessibleAction ? control.ToolTip.text : ""
    Accessible.focusable: accessibleAction
    Accessible.focused: accessibleAction && activeFocus
    // Web accessibility uses a fresh fixed-role object for each actual action lifetime.
    Accessible.ignored: Qt.platform.os === "wasm"
    onAccessibleActionChanged: ApplicationInfo.statusItemActionChanged(control, control.Accessible, accessibleAction)
    Component.onCompleted: ApplicationInfo.statusItemActionChanged(control, control.Accessible, accessibleAction)
    Component.onDestruction: ApplicationInfo.statusItemActionChanged(control, control.Accessible, false)
    function pressAccessibleAction() {
        ApplicationInfo.statusItemPress(control);
    }

    Loader {
        anchors.fill: parent
        active: Qt.platform.os === "wasm" && control.accessibleAction
        sourceComponent: Component {
            Item {
                id: accessibleButton
                objectName: control.objectName + ".accessibleAction"
                anchors.fill: parent
                Accessible.role: Accessible.Button
                Accessible.name: control.valueText
                Accessible.description: control.ToolTip.text
                Accessible.focusable: true
                Accessible.focused: accessibleButton.activeFocus
                Accessible.onPressAction: ApplicationInfo.statusItemPress(control)
            }
        }
    }

    visible: shown
    anchors.verticalCenter: parent ? parent.verticalCenter : undefined
    // Whole pixels, so the fit area's items, the round buttons among them, sit on the pixel grid.
    implicitWidth: Math.ceil(Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding))
    padding: 0
    // A clickable or framed item keeps its frame clear of its icon and text (the owner, 2026-10-13). A framed one has
    // less space between its icon and word and more after the word, so the three look even, and with its icon alone it
    // is as wide as it is tall, the icon centred (the owner, 2026-10-26).
    // An icon alone is centred by what it draws, not its advance: a chevron's ink sits off its advance's middle.
    leftPadding: iconOnly ? frameHeight / 2 - ink.tightBoundingRect.x - ink.tightBoundingRect.width / 2 : framed ? framedLeftPadding : clickable ? sidePadding : 0
    rightPadding: iconOnly ? frameHeight - iconLabel.implicitWidth - leftPadding : wordShown ? afterWordPadding : leftPadding
    font.family: EaStyle.Fonts.fontFamily
    font.pixelSize: EaStyle.Sizes.fontPixelSize

    // A clickable item is a button for the keyboard too, as the sidebar's fit buttons were: Tab reaches it, Space, Enter
    // or Return activates it, it shows its focus, and an unavailable one does neither. Assistive tools see the action
    // above.
    // Kept while focused: Qt refuses to take the tab focus from the focused item (a fit stopping greys the button).
    focusPolicy: clickable || activeFocus ? Qt.StrongFocus : Qt.NoFocus
    Keys.onPressed: event => ApplicationInfo.statusItemKeyPressed(control, event)

    contentItem: Row {
        id: contentRow
        spacing: control.framed ? Math.round(control.font.pixelSize * 0.4) : AppSizes.statusIconSpacing

        EaElements.Label {
            id: iconLabel
            visible: control.keyIcon !== ""
            Accessible.ignored: control.accessibleAction
            anchors.verticalCenter: parent.verticalCenter
            height: font.pixelSize
            verticalAlignment: Text.AlignVCenter
            leftPadding: control.unusedRoom
            readonly property var resolvedIcon: EaStyle.Fonts.icon(control.keyIcon)
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            font.pixelSize: control.iconPixelSize
            color: control.hoverTinted ? EaStyle.Colors.themeAccent : control.iconColor
            Behavior on color {
                EaAnimations.ThemeChange {}
            }
            text: resolvedIcon.text
        }
        EaElements.Label {
            id: keyLabel
            Accessible.ignored: control.accessibleAction
            visible: control.showKey && !control.framed
            anchors.verticalCenter: parent.verticalCenter
            height: font.pixelSize
            verticalAlignment: Text.AlignVCenter
            font.family: control.font.family
            font.pixelSize: control.font.pixelSize
            color: EaStyle.Colors.statusBarTextForeground
            Behavior on color {
                EaAnimations.ThemeChange {}
            }
            text: control.keyText
        }
        Item {
            visible: !control.framed
            anchors.verticalCenter: parent.verticalCenter
            width: control.valueWidth
            height: value.height

            DigitText {
                id: value
                Accessible.ignored: control.accessibleAction
                objectName: "statusBar.fit.value"
                anchors.right: parent.right
                font: control.font
                color: control.valueColor
                text: control.valueText
                onImplicitWidthChanged: if (control.holding)
                    control.heldWidth = Math.max(control.heldWidth, implicitWidth)
            }
        }
        // A framed item's word, a plain label centred as its icon is: DigitText sets its digits on the font's
        // ascent, which leaves a word a pixel low in the frame.
        EaElements.Label {
            id: word
            Accessible.ignored: control.accessibleAction
            visible: control.wordShown
            anchors.verticalCenter: parent.verticalCenter
            font: control.font
            color: control.hoverTinted ? EaStyle.Colors.themeAccent : control.valueColor
            Behavior on color {
                EaAnimations.ThemeChange {}
            }
            text: control.valueText
        }
    }

    DigitText {
        id: reserve
        visible: false
        font: control.font
        text: control.reservedText
    }

    // A clickable item highlights on hover, as the bar's Messages item does; a framed one is a pill as tall as the
    // progress bar.
    background: Item {
        Rectangle {
            id: frame
            readonly property int outline: control.framed && control.outlined ? 1 : 0

            anchors.verticalCenter: parent.verticalCenter
            x: -outline
            width: parent.width + 2 * outline
            height: control.frameHeight + 2 * outline
            radius: control.framed ? height / 2 : 2
            visible: control.framed || (control.clickable && hover.hovered)
            readonly property bool emphasized: control.clickable && (hover.hovered || control.emphasizePressAndFocus && (tap.pressed || control.visualFocus))
            color: !control.framed ? AppColors.hoverHighlight : emphasized ? control.frameHoverColor : control.frameColor
            Behavior on color {
                EaAnimations.ThemeChange {}
            }
            // The keyboard focus: an accent border, inside a frame that has none of its own.
            border.width: control.visualFocus && control.clickable ? Math.max(outline, 1) : outline
            border.color: control.visualFocus && control.clickable ? control.focusBorderColor : control.frameBorderColor
        }
    }
    readonly property Item tutorialFrame: framed ? frame : null

    TextMetrics {
        id: ink
        font: iconLabel.font
        text: iconLabel.text
    }
    HoverHandler {
        id: hover
        cursorShape: control.clickable ? Qt.PointingHandCursor : Qt.ArrowCursor
    }
    TapHandler {
        id: tap
        enabled: control.clickable
        // A press of any length is a click: with the default limit one held for 0.8 s is lost.
        longPressThreshold: 0
        property string pressedOperation: ""
        onPressedChanged: {
            if (pressed)
                pressedOperation = control.operation;
        }
        onTapped: {
            if (pressedOperation === control.operation)
                control.clicked();
        }
    }

    EaElements.ToolTip {
        text: control.ToolTip.text
        requested: hover.hovered
    }
}
