// SPDX-License-Identifier: BSD-3-Clause
// Pinned gui-components copy; upstream draws its text on one line however long, above
// its control. Here the text wraps at one width shared by every tooltip in the app, about 45 characters of the app's
// font, and never past the window; wrapped text aligns left in lines of balanced length, so no short word is left alone
// on the last one. The tooltip sits below its control, or above it where there is no room below: never over it.
pragma ComponentBehavior: Bound
import QtQuick
import edi.app
import QtQuick.Effects
import QtQuick.Controls.Material.impl
import QtQuick.Templates as T

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Animations as EaAnimations
import EasyApplication.Gui.Elements as EaElements

T.ToolTip {
    id: control

    property color textColor: EaStyle.Colors.themeForeground
    property bool warning: false
    property color backgroundColor: warning ? Qt.tint(EaStyle.Colors.toolTipBackground, Qt.alpha(EaStyle.Colors.red, 0.15)) : EaStyle.Colors.toolTipBackground
    property color borderColor: warning ? EaStyle.Colors.red : EaStyle.Colors.toolTipBorder
    property real backgroundOpacity: 0.9
    property real arrowLength: EaStyle.Sizes.fontPixelSize * 0.707
    property int borderRadius: 0.25 * EaStyle.Sizes.fontPixelSize
    property int textFormat: Text.PlainText //Text.RichText

    // Where the tooltip is wanted, usually while the pointer is on its control. Set this, not `visible`: whether it
    // opens is the tooltip level's decision (EaGlobals.Vars.toolTipAllowed), after the level's delay.
    property bool requested: false
    // A control whose label or icon already says what it does: its tooltip opens only at level All.
    property bool selfExplanatory: false
    // The value under the pointer in a chart is a reading of the chart, no hover text of a control: it shows at every
    // tooltip level and at once (edi ADR-0076).
    property bool reading: false
    // A tooltip created already requested (in a Loader, say) shows only once it is complete, so that its delay is set
    // when it asks to be shown and the wait starts.
    property bool created: false
    // A value's mark (ValueBadge), drawn after the text in the text's colour with its words under it: a slider's value
    // carries the mark of the parameter it moves, as the tables do (edi ADR-0116 §8).
    property ValueBadge markBadge: null
    visible: created && requested && text !== "" && (reading || EaGlobals.Vars.toolTipAllowed(selfExplanatory, parent !== null && !parent.enabled))
    delay: reading ? 0 : EaGlobals.Vars.toolTipDelay
    Component.onCompleted: created = true
    // A tooltip asked to hold a long text (a log) names its control in the run log: the text is cut to 2000
    // characters and 12 lines, and the shadow is drawn only under the largest texture.
    onOpened: {
        if (text.length <= 2000 && implicitHeight <= (parent ? parent.Window.height : Infinity))
            return;
        const names = [];
        for (let at = parent; at && names.length < 4; at = at.parent)
            if (at.objectName)
                names.push(at.objectName);
        console.warn(`tooltip: ${text.length} characters, ${Math.round(implicitWidth)}x${Math.round(implicitHeight)} px, on ${names.join(" < ") || "an unnamed control"}`);
    }

    property int enterAnimationDuration: 1000
    property int exitAnimationDuration: 500

    // The widest the text runs before it wraps: the shared width, or the window less the tooltip's own margins and
    // padding where the window is narrower.
    readonly property real maxTextWidth: Math.min(EaStyle.Sizes.fontPixelSize * 22, (control.parent ? control.parent.Window.width : Infinity) - 2 * control.margins - control.leftPadding - control.rightPadding)

    property int guidesCount: 0
    property int currentGuideIndex: 0
    property alias controlButtons: controlButtons.data

    // Between the control and the tooltip.
    readonly property real gap: EaStyle.Sizes.fontPixelSize * 0.5

    x: parent ? (parent.width - implicitWidth) / 2 : 0
    y: parent ? parent.height + gap : 0
    // Below, unless the window has no room for it there; worked out as it opens, where the control is now, and again
    // when its height changes: its text wraps only after it has been placed, and can change while it is shown. One that
    // is above stays there, its lower edge where it was. Written once the height has settled, not bound: a place given
    // while the popup is being laid out is lost.
    property bool above: false
    readonly property real controlHeight: parent ? parent.height : 0
    function place() {
        if (!parent)
            return;
        const top = parent.mapToItem(null, 0, 0).y;
        const fitsAbove = top - gap - implicitHeight >= margins;
        const fitsBelow = top + parent.height + gap + implicitHeight <= parent.Window.height - margins;
        above = fitsAbove && (above || !fitsBelow);
        y = above ? -gap - implicitHeight : parent.height + gap;
    }
    onImplicitHeightChanged: Qt.callLater(place)
    onControlHeightChanged: Qt.callLater(place)
    onParentChanged: {
        above = false;
        Qt.callLater(place);
    }
    onAboutToShow: {
        above = false;
        place();
        // Above the dialog its control is in.
        z = AppState.popupLevel(parent, T.Overlay.overlay);
        ApplicationInfo.toolTipAboutToShow();
    }

    implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, contentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, contentHeight + topPadding + bottomPadding)

    margins: EaStyle.Sizes.fontPixelSize
    leftPadding: EaStyle.Sizes.fontPixelSize
    rightPadding: EaStyle.Sizes.fontPixelSize
    topPadding: EaStyle.Sizes.fontPixelSize + control.arrowLength
    bottomPadding: EaStyle.Sizes.fontPixelSize + control.arrowLength
    //horizontalPadding: EaStyle.Sizes.fontPixelSize * 1.15

    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent | T.Popup.CloseOnReleaseOutsideParent

    font.family: EaStyle.Fonts.fontFamily
    font.pixelSize: EaStyle.Sizes.fontPixelSize

    contentItem: Column {
        spacing: EaStyle.Sizes.fontPixelSize * 2

        // Top dots to highlight current index
        Row {
            visible: control.guidesCount
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: EaStyle.Sizes.fontPixelSize * 0.5

            Repeater {
                model: control.guidesCount

                Rectangle {
                    required property int index
                    width: EaStyle.Sizes.fontPixelSize * 0.5
                    height: EaStyle.Sizes.fontPixelSize * 0.5
                    radius: EaStyle.Sizes.fontPixelSize * 0.25
                    opacity: 0.5

                    color: index === control.currentGuideIndex ? EaStyle.Colors.themeForeground : EaStyle.Colors.themeForegroundDisabled
                    Behavior on color {
                        EaAnimations.ThemeChange {}
                    }
                }
            }
        }

        // Main text, with a value's mark after it and the mark's words under it where a caller gives one.
        Column {
            id: mainText

            readonly property bool marked: control.markBadge !== null && control.markBadge.shown

            Row {
                anchors.horizontalCenter: parent.horizontalCenter

                EaElements.Label {
                    // Wider than the shared width, the text wraps into as few lines as it needs, of balanced length: the
                    // natural width shared out over them, with a little room for a word that does not split evenly.
                    readonly property bool wraps: implicitWidth > control.maxTextWidth
                    readonly property int lines: Math.ceil(implicitWidth / control.maxTextWidth)

                    width: wraps ? Math.min(control.maxTextWidth, Math.ceil(implicitWidth / lines) + EaStyle.Sizes.fontPixelSize * 2) : implicitWidth
                    wrapMode: Text.Wrap
                    // A few lines at most, never a whole log: a tooltip of hundreds of lines was taller than the window and its
                    // shadow larger than a texture may be, redrawn at every frame (the owner, 2026-11-23).
                    maximumLineCount: 12
                    elide: Text.ElideRight
                    text: control.text.length > 2000 ? control.text.slice(0, 2000) : control.text
                    textFormat: control.textFormat
                    horizontalAlignment: wraps ? Text.AlignLeft : Text.AlignHCenter

                    font: control.font

                    color: control.textColor
                }
                ValueMark {
                    badge: mainText.marked ? control.markBadge : null
                    color: control.textColor
                    pixelSize: control.font.pixelSize
                }
            }
            EaElements.Label {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: mainText.marked
                width: Math.min(implicitWidth, control.maxTextWidth)
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                text: mainText.marked ? control.markBadge.title : ""
                font: control.font
                color: EaStyle.Colors.themeForegroundMinor
            }
        }

        // Bottom buttons
        Row {
            id: controlButtons

            anchors.horizontalCenter: parent.horizontalCenter
            spacing: EaStyle.Sizes.fontPixelSize
        }
    }

    background: Item {
        opacity: control.backgroundOpacity

        // No shadow for a tooltip too large for one texture (at four device pixels per pixel).
        layer.enabled: control.width < 2000 && control.height < 2000
        layer.effect: EaElements.ToolTipShadow {
            shadowColor: control.borderColor
        }

        Rectangle {
            x: -control.x - width / 2 + control.parent.width / 2
            y: control.y >= 0 ? control.arrowLength * 0.207 + 1 : parent.height - control.arrowLength * 1.707 - 1

            width: control.arrowLength / 0.707
            height: control.arrowLength / 0.707
            rotation: 45

            color: control.backgroundColor
        }
        Rectangle {
            y: control.arrowLength
            width: parent.width
            height: parent.height - 2 * control.arrowLength

            radius: control.borderRadius
            color: control.backgroundColor
        }
    }

    enter: Transition {
        NumberAnimation {
            property: "opacity"
            from: 0.0
            to: 1.0
            easing.type: Easing.OutQuad
            duration: control.enterAnimationDuration
        }
    }

    exit: Transition {
        NumberAnimation {
            property: "opacity"
            from: 1.0
            to: 0.0
            easing.type: Easing.InQuad
            duration: control.exitAnimationDuration
        }
    }
}
