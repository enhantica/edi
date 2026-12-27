// SPDX-License-Identifier: BSD-3-Clause
// Pinned gui-components copy; upstream's value tooltip follows the tooltip level. Here the value beside
// the handle of a slider being dragged is always shown, at once; on hover it follows the level (edi ADR-0076).
import QtQuick
import QtQuick.Templates as T
import QtQuick.Controls.Material
import QtQuick.Controls.Material.impl

import EasyApplication.Gui.Logic as EaLogic
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Animations as EaAnimations
import EasyApplication.Gui.Elements as EaElements

import edi.app

T.Slider {
    id: control

    // The bubble's text while enabled, the value by default; a caller may give its own (an input, never the shown text,
    // which a disabled slider's reason replaces).
    property string toolTipText: EaLogic.Utils.toDefaultPrecision(control.value)
    property bool toolTipSelfExplanatory: false
    // The parameter whose value the tooltip shows: a constrained or shared one gets its mark after the value, its words
    // under it and its colour, as in the tables (edi ADR-0116).
    property ParameterItem badgeItem: null

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitHandleWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, implicitHandleHeight + topPadding + bottomPadding)

    padding: 6

    handle: EaElements.SliderHandle {
        x: control.leftPadding + (control.horizontal ? control.visualPosition * (control.availableWidth - width) : (control.availableWidth - width) / 2)
        y: control.topPadding + (control.horizontal ? (control.availableHeight - height) / 2 : control.visualPosition * (control.availableHeight - height))
        value: control.value
        handleHasFocus: control.visualFocus
        handlePressed: control.pressed
        handleHovered: control.hovered

        // The value while it is dragged or hovered; on a disabled slider with a tooltip of its own, that text, which
        // says why it is disabled.
        EaElements.ToolTip {
            id: toolTip

            // The mark after a shared or constrained value, and its words under it (ValueBadge, drawn by ValueMark).
            readonly property ValueBadge valueBadge: ValueBadge {
                item: toolTip.reason ? null : control.badgeItem
            }

            readonly property bool reason: !control.enabled && control.T.ToolTip.text !== ""
            requested: control.pressed || toolTipHover.hovered
            text: reason ? control.T.ToolTip.text : control.toolTipText
            markBadge: valueBadge
            selfExplanatory: control.toolTipSelfExplanatory
            // The value beside the handle while it is dragged is no hover text: always shown, at once. On hover it follows
            // the tooltip level and the delay, as every hover text (edi ADR-0076).
            readonly property bool dragged: control.pressed && !reason
            visible: created && requested && text !== "" && (dragged || EaGlobals.Vars.toolTipAllowed(selfExplanatory, !control.enabled))
            delay: dragged ? 0 : EaGlobals.Vars.toolTipDelay
            textColor: !toolTip.valueBadge.shown ? EaStyle.Colors.themeForeground : toolTip.valueBadge.constrained ? EaStyle.Colors.themeForegroundMinor : AppColors.shared
        }
    }

    // Reports hover on a disabled slider too.
    HoverHandler {
        id: toolTipHover
    }

    background: Rectangle {
        x: control.leftPadding + (control.horizontal ? 0 : (control.availableWidth - width) / 2)
        y: control.topPadding + (control.horizontal ? (control.availableHeight - height) / 2 : 0)
        implicitWidth: control.horizontal ? 200 : 4
        implicitHeight: control.horizontal ? 4 : 200
        width: control.horizontal ? control.availableWidth : implicitWidth
        height: control.horizontal ? implicitHeight : control.availableHeight

        radius: 2
        scale: control.horizontal && control.mirrored ? -1 : 1
        color: EaStyle.Colors.appBorder
        Behavior on color {
            EaAnimations.ThemeChange {}
        }

        Rectangle {
            y: control.horizontal ? 0 : control.visualPosition * parent.height
            width: control.horizontal ? control.position * parent.width : 4
            height: control.horizontal ? 4 : control.position * parent.height

            radius: 2
            color: EaStyle.Colors.themeForegroundHovered
            Behavior on color {
                EaAnimations.ThemeChange {}
            }
        }
    }
}
