// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Animations as EaAnimations
import EasyApplication.Gui.Elements as EaElements

// The status bar's fit progress (edi ADR-0017 §17): a rounded bar with its text inside. A scan fills it by
// file count (`fraction`); a single fit, whose length is not known, fills it with moving stripes
// (`indeterminate`). The text is drawn twice, in the bar's ink over the track and in black
// over the fill, whose blue and lighter stripes it reads best on in both themes.
Item {
    id: bar

    property real fraction: 0
    property bool indeterminate: false
    property string text: ""
    // The beginning of the text that is always shown in full; what follows it gives way first.
    property string leadingText: ""
    property string toolTipHelp: ""
    property bool fitting: true
    property int fittedCount: 0
    property int downloadLocal: 0
    property int downloadTotal: 0

    readonly property bool buffering: downloadTotal > 0 && downloadLocal < downloadTotal
    readonly property real bufferFraction: buffering ? Math.max(0, downloadLocal) / downloadTotal : 0
    readonly property real fittedFraction: buffering && fitting ? Math.max(0, Math.min(1, fittedCount / downloadTotal)) : 0
    readonly property string downloadText: Math.max(0, downloadLocal) + "/" + downloadTotal
    readonly property string fittedText: fittedCount + "/" + downloadTotal + " · " + Math.round(fittedFraction * 100) + "%"
    readonly property string displayText: !buffering ? text : fitting ? fittedText + " · " + downloadText : downloadText
    readonly property bool striped: indeterminate && !buffering

    visible: fitting || buffering

    // The count and percentage lead and the file's distinguishing end closes the text: a narrow bar cuts the middle,
    // the whole text in the tooltip (the owner, 2026-11-17).
    HoverHandler {
        id: progressHover
    }
    Loader {
        readonly property bool showsHelp: bar.toolTipHelp !== "" && EaGlobals.Vars.toolTipAllowed(false, !bar.enabled)
        active: progressHover.hovered && (showsHelp || bar.displayText !== "")
        sourceComponent: showsHelp ? progressHelp : progressData
    }
    component ProgressToolTip: EaElements.ToolTip {
        parent: bar
        requested: true
    }
    Component {
        id: progressHelp
        ProgressToolTip {
            text: EaGlobals.Vars.toolTipComposed(bar.toolTipHelp, bar.displayText, true)
        }
    }
    Component {
        id: progressData
        ProgressToolTip {
            text: bar.displayText
            data: true
        }
    }
    property string fontFamily: EaStyle.Fonts.fontFamily
    property real pixelSize: EaStyle.Sizes.fontPixelSize * 0.85

    readonly property real fillWidth: striped ? width : width * (buffering ? fittedFraction : Math.max(0, Math.min(1, fraction)))
    readonly property color accent: EaStyle.Colors.themeAccent
    readonly property color fillInk: EaStyle.Colors.textOnProgress
    readonly property color stripe: Qt.tint(EaStyle.Colors.themeAccent, Qt.rgba(1, 1, 1, 0.38))
    // The text's baseline, so that its digits sit in the bar's middle: the font's line box, with its taller ascent,
    // would set them high (the owner, 2026-10-13).
    readonly property real digitHeight: -metrics.tightBoundingRect("0").y
    readonly property real textBaseline: Math.round((height + digitHeight) / 2)
    // The text's own width, for a bar sized to it.
    readonly property real textWidth: metrics.advanceWidth(text)

    implicitHeight: Math.round(EaStyle.Sizes.fontPixelSize * 1.3)

    // What the bar shows, for screen readers and the browser checks.
    Accessible.role: Accessible.ProgressBar
    Accessible.name: bar.displayText

    // The track.
    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: Qt.rgba(bar.accent.r, bar.accent.g, bar.accent.b, 0.17)
        Behavior on color {
            EaAnimations.ThemeChange {}
        }
    }

    Rectangle {
        objectName: "downloadFill"
        width: bar.width * bar.bufferFraction
        height: bar.height
        visible: width > 0
        radius: height / 2
        color: Qt.rgba(bar.accent.r, bar.accent.g, bar.accent.b, 0.38)
    }

    // The fill: a plain pill for a scan, stripes for a single fit, clipped to the pill on a canvas.
    Canvas {
        id: fill
        objectName: "fitFill"

        property real offset: 0

        width: bar.fillWidth
        height: bar.height
        visible: width > 0

        onOffsetChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onVisibleChanged: requestPaint()

        onPaint: {
            const context = getContext("2d");
            context.reset();
            const r = height / 2;
            context.beginPath();
            context.moveTo(r, 0);
            context.lineTo(width - r, 0);
            context.arc(width - r, r, r, -Math.PI / 2, Math.PI / 2, false);
            context.lineTo(r, height);
            context.arc(r, r, r, Math.PI / 2, 3 * Math.PI / 2, false);
            context.closePath();
            context.fillStyle = bar.accent;
            context.fill();
            if (!bar.striped)
                return;
            context.clip();
            context.fillStyle = bar.stripe;
            const period = height * 1.25;
            for (let x = -2 * height + offset; x < width + height; x += period) {
                context.beginPath();
                context.moveTo(x, height);
                context.lineTo(x + height, 0);
                context.lineTo(x + height + period / 2, 0);
                context.lineTo(x + period / 2, height);
                context.closePath();
                context.fill();
            }
        }

        NumberAnimation on offset {
            running: bar.striped && bar.visible
            loops: Animation.Infinite
            from: 0
            to: bar.height * 1.25
            duration: 600
        }
    }

    FontMetrics {
        id: metrics
        font.family: bar.fontFamily
        font.pixelSize: bar.pixelSize
    }
    component CaptionText: Text {
        y: bar.textBaseline - baselineOffset
        font.family: bar.fontFamily
        font.pixelSize: bar.pixelSize
    }
    readonly property string lead: leadingText !== "" && text.startsWith(leadingText) ? leadingText : ""
    // The width that shows the leading text and enough of the rest to read.
    readonly property real leadingWidth: lead === "" ? 0 : metrics.advanceWidth(lead) + height + pixelSize * (text === lead ? 0 : 7)
    component PlainCaption: Item {
        id: plain

        required property color color
        x: bar.height / 2
        width: Math.max(0, bar.width - bar.height)
        height: bar.height
        visible: !bar.buffering

        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            CaptionText {
                id: leading
                visible: text !== ""
                color: plain.color
                text: bar.lead
            }
            CaptionText {
                width: Math.min(implicitWidth, Math.max(0, plain.width - (leading.visible ? leading.width : 0)))
                elide: Text.ElideMiddle
                color: plain.color
                text: bar.text.slice(bar.lead.length)
            }
        }
    }
    component CaptionIcon: Text {
        required property string iconName
        readonly property var icon: EaStyle.Fonts.icon(iconName)
        anchors.verticalCenter: parent.verticalCenter
        font.family: icon.family
        font.styleName: icon.style
        font.pixelSize: bar.pixelSize
        text: icon.text
    }
    component BufferCaption: Row {
        id: caption

        required property color ink
        x: Math.round((bar.width - width) / 2)
        height: bar.height
        spacing: Math.round(bar.pixelSize * 0.4)
        visible: bar.buffering

        CaptionIcon {
            visible: bar.fitting
            iconName: "ed:minimizer"
            color: caption.ink
        }
        CaptionText {
            visible: bar.fitting
            text: bar.fittedText + " ·"
            color: caption.ink
        }
        CaptionIcon {
            iconName: "ed:download"
            color: caption.ink
        }
        CaptionText {
            text: bar.downloadText
            color: caption.ink
        }
    }
    // Each text only over its own part: one over the other would blur its edges.
    Item {
        x: bar.fillWidth
        width: bar.width - x
        height: bar.height
        clip: true

        Item {
            x: -parent.x
            width: bar.width
            height: bar.height

            PlainCaption {
                color: EaStyle.Colors.themeForeground
            }
            BufferCaption {
                objectName: "downloadCaption"
                ink: EaStyle.Colors.themeForeground
            }
        }
    }
    Item {
        width: bar.fillWidth
        height: bar.height
        clip: true

        PlainCaption {
            color: bar.fillInk
        }
        BufferCaption {
            ink: bar.fillInk
        }
    }
}
