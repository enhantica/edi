// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import QtQuick.Controls
import QtQuick.Controls.impl

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Animations as EaAnimations
import EasyApplication.Gui.Elements as EaElements

T.MenuItem {
    id: control

    // An icon from the icon font, drawn before the text; every button in a popup has one.
    property string fontIcon: ""

    property color color: EaStyle.Colors.themeAccent

    property int textFormat: Text.RichText
    property int elide: Text.ElideMiddle
    property string elidedToolTipText: ""
    property bool warned: false
    // Whether the option can be chosen. Its look follows this: `enabled` is false in a closing menu too.
    property bool allowed: true
    enabled: allowed
    property bool toolTipSelfExplanatory: false

    HoverHandler {
        id: toolTipHover
        blocking: false
    }
    Loader {
        id: toolTipLoader
        active: toolTipHover.hovered && (control.ToolTip.text !== "" || !control.warned && control.elidedToolTipText !== "")
        sourceComponent: control.warned ? refusalTip : itemTip
    }
    Component {
        id: refusalTip
        EaElements.ToolTip {
            parent: control
            requested: control.warned && toolTipHover.hovered
            text: control.ToolTip.text
            warning: true
        }
    }
    Component {
        id: itemTip
        EaElements.ToolTip {
            parent: control
            requested: !control.warned && toolTipHover.hovered
            text: EaGlobals.Vars.toolTipComposed(control.ToolTip.text, control.elidedToolTipText, control.elidedToolTipText !== "")
            selfExplanatory: control.toolTipSelfExplanatory && control.elidedToolTipText === ""
        }
    }

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, implicitContentHeight + topPadding + bottomPadding, implicitIndicatorHeight + topPadding + bottomPadding)

    padding: 16
    ///verticalPadding: Material.menuItemVerticalPadding
    spacing: 16

    icon.width: EaStyle.Sizes.mediumIconPixelSize
    icon.height: EaStyle.Sizes.mediumIconPixelSize
    ///icon.color: enabled ? Material.foreground : Material.hintTextColor

    indicator: EaElements.CheckIndicator {
        x: control.text ? (control.mirrored ? control.width - width - control.rightPadding : control.leftPadding) : control.leftPadding + (control.availableWidth - width) / 2
        y: control.topPadding + (control.availableHeight - height) / 2
        visible: control.checkable
        control: control
        checkState: control.checked ? Qt.Checked : Qt.Unchecked
    }

    arrow: ColorImage {
        x: control.mirrored ? control.padding : control.width - width - control.padding
        y: control.topPadding + (control.availableHeight - height) / 2

        visible: control.subMenu
        mirror: control.mirrored
        ///color: control.enabled ? control.Material.foreground : control.Material.hintTextColor
        ///source: "qrc:/qt-project.org/imports/QtQuick/Controls.2/Material/images/arrow-indicator.png"
    }

    contentItem: Label {
        readonly property real arrowPadding: control.subMenu && control.arrow ? control.arrow.width + control.spacing : 0
        readonly property real indicatorPadding: control.checkable && control.indicator ? control.indicator.width + control.spacing : 0
        readonly property real iconPadding: control.fontIcon !== "" ? iconLabel.implicitWidth + EaStyle.Sizes.fontPixelSize * 0.5 : 0
        leftPadding: (!control.mirrored ? indicatorPadding : arrowPadding) + iconPadding
        rightPadding: control.mirrored ? indicatorPadding : arrowPadding

        font: control.font
        verticalAlignment: Text.AlignVCenter

        textFormat: control.textFormat
        elide: control.elide

        text: control.text

        color: EaStyle.Colors.themeForeground
        Behavior on color {
            EaAnimations.ThemeChange {}
        }

        Label {
            id: iconLabel
            visible: control.fontIcon !== ""
            x: parent.leftPadding - parent.iconPadding
            anchors.verticalCenter: parent.verticalCenter
            readonly property var resolvedIcon: EaStyle.Fonts.icon(control.fontIcon)
            font.family: resolvedIcon.family
            font.styleName: resolvedIcon.style
            font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
            text: resolvedIcon.text
            color: EaStyle.Colors.themeForeground
        }
    }

    // Drawn under the pointer only, so not a box of its own.
    readonly property bool backgroundAtRest: false
    background: Rectangle {
        implicitWidth: 200
        //height: 20//control.height
        ///implicitHeight: control.Material.menuItemHeight
        ///color: control.highlighted ? control.Material.listHighlightColor : "transparent"
        color: control.hovered ? EaStyle.Colors.appBarButtonBackgroundHovered : "transparent"
        Behavior on color {
            PropertyAnimation {
                duration: control.hovered ? 500 : 0
                alwaysRunToEnd: true
                easing.type: Easing.OutCubic
            }
        }
        /*
        Behavior on color {
            PropertyAnimation {
                duration: Globals.Variables.themeChangeTime
                //alwaysRunToEnd: true
                easing.type: Easing.OutQuint
            }
        }*/
        /*
        Ripple {
            width: parent.width
            height: parent.height

            clip: visible
            pressed: control.pressed
            anchor: control
            active: control.down || control.highlighted
            color: control.Material.rippleColor
        }
        */
    }
}
