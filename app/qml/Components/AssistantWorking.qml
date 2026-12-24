// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.impl as ControlsImpl
import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements
import edi.app

EaElements.Label {
    id: workStatus
    required property AssistantViewModel assistant
    property bool presented: true
    readonly property bool working: assistant !== null && assistant.state === "agent_active"
    visible: presented && working
    // Elided rather than clipped: a clip would cut the turning glyph at the label's left edge.
    elide: Text.ElideRight
    text: ApplicationInfo.workingText()
    textFormat: Text.PlainText
    color: EaStyle.Colors.themeAccent
    Accessible.name: text
    // The shared clock picks the glyph and turns it, so every copy shows the same frame.
    readonly property int variant: AssistantWorkingClock.variant
    readonly property int elapsedSeconds: AssistantWorkingClock.elapsedSeconds
    // As tall as the composer's microphone glyph (the owner, 2026-12-14), measured from the glyph itself.
    readonly property var micIcon: EaStyle.Fonts.icon("ed:voice-input")
    readonly property real iconExtent: Math.round(micInk.tightBoundingRect.height)
    readonly property real rotationExtent: iconExtent
    leftPadding: rotationExtent + AppSizes.unit * 0.5
    // Use the rendered Label baseline, including its actual padding/alignment.
    readonly property real textInkCenter: baselineOffset + textInk.tightBoundingRect.y + textInk.tightBoundingRect.height / 2
    readonly property real naturalTextInkCenter: textMetrics.ascent + textInk.tightBoundingRect.y + textInk.tightBoundingRect.height / 2
    topPadding: Math.max(0, rotationExtent / 2 - naturalTextInkCenter)
    // The line's height, not contentHeight, which an elided text changes with its size.
    readonly property real lineExtent: topPadding + Math.ceil(textMetrics.height) + bottomPadding
    bottomPadding: Math.max(0, rotationExtent / 2 - (textMetrics.height - naturalTextInkCenter))
    TextMetrics {
        id: micInk
        font.family: workStatus.micIcon.family
        font.styleName: workStatus.micIcon.style
        font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
        text: workStatus.micIcon.text
    }
    FontMetrics {
        id: textMetrics
        font: workStatus.font
    }
    // IconLine aligns inline symbols to capital ink, excluding descenders.
    TextMetrics {
        id: textInk
        font: workStatus.font
        renderType: workStatus.renderType
        text: "H"
    }
    onWorkingChanged: AssistantWorkingClock.workers += working ? 1 : -1
    Component.onCompleted: if (working)
        AssistantWorkingClock.workers += 1
    Component.onDestruction: if (working)
        AssistantWorkingClock.workers -= 1
    Item {
        width: workStatus.rotationExtent
        height: width
        anchors.left: parent.left
        y: workStatus.textInkCenter - height / 2
        Item {
            id: workGlyph
            width: workStatus.iconExtent
            height: width
            anchors.centerIn: parent
            rotation: AssistantWorkingClock.glyphRotation
            ControlsImpl.IconImage {
                // The ring's ink spans 14.5 of its 16-unit box; the dots fill theirs.
                readonly property real inkShare: workStatus.variant === 1 ? 1 : 14.5 / 16
                anchors.centerIn: parent
                width: workStatus.iconExtent / inkShare
                height: width
                visible: workStatus.variant !== 2
                source: workStatus.variant === 1 ? "../../resources/logo/AssistantWorking.svg" : "../../resources/logo/AssistantSpinner.svg"
                sourceSize: Qt.size(width, height)
                color: EaStyle.Colors.themeAccent
                fillMode: Image.PreserveAspectFit
                Accessible.ignored: true
            }
            TextMetrics {
                id: robotMetrics
                text: robotGlyph.text
                font: robotGlyph.font
            }
            Item {
                anchors.centerIn: parent
                visible: workStatus.variant === 2
                width: robotMetrics.tightBoundingRect.width
                height: robotMetrics.tightBoundingRect.height
                scale: height > 0 ? workStatus.iconExtent / Math.max(width, height) : 1
                EaElements.Label {
                    id: robotGlyph
                    objectName: "assistant.working.robot"
                    // The app bar's own assistant icon.
                    readonly property var icon: EaStyle.Fonts.icon("ed:assistant")
                    x: -robotMetrics.tightBoundingRect.x
                    y: -robotMetrics.tightBoundingRect.y - baselineOffset
                    text: icon.text
                    font.family: icon.family
                    font.styleName: icon.style
                    font.pixelSize: EaStyle.Sizes.mediumIconPixelSize
                    color: EaStyle.Colors.themeAccent
                    Accessible.ignored: true
                }
            }
        }
    }
    // Whether this copy's glyph turns with the shared clock.
    QtObject {
        objectName: "assistant.working.rotation"
        readonly property bool running: workStatus.working && AssistantWorkingClock.animating
    }
}
