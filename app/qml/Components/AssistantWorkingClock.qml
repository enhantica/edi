// SPDX-License-Identifier: BSD-3-Clause
pragma Singleton
import QtQuick
import EasyApplication.Gui.Style as EaStyle
import edi.app

// One clock for every working indicator, so the chat and the status bar show the same glyph at the same angle.
// The indicators count themselves in while their assistant works.
Item {
    id: workStatus
    property int workers: 0
    readonly property bool working: workers > 0
    property int variant: ApplicationInfo.workingInitialVariant()
    property double workingSince: 0
    property int elapsedSeconds: 0
    property double rotationStartedAt: 0
    property double variantSwitchDeadline: 0
    readonly property bool animating: working && EaStyle.Times.translationChange > 0
    readonly property real glyphRotation: workGlyph.rotation
    onWorkingChanged: ApplicationInfo.workingStateChanged(0)
    onAnimatingChanged: ApplicationInfo.workingStateChanged(1)
    Component.onCompleted: ApplicationInfo.workingStateChanged(2)
    function scheduleVariantChange() {
        ApplicationInfo.workingScheduleVariant();
    }
    function changeVariant() {
        ApplicationInfo.workingChangeVariant();
    }
    Timer {
        interval: 1000
        repeat: true
        running: workStatus.working
        onTriggered: ApplicationInfo.workingElapsed()
    }
    Timer {
        id: variantCadence
        onTriggered: ApplicationInfo.workingCadence(false)
    }
    Timer {
        id: peakSwitch
        onTriggered: ApplicationInfo.workingCadence(true)
    }
    // Not drawn: the indicators copy its angle.
    Item {
        id: workGlyph
    }
    // A GUI-thread animation, since a render-thread animator would not report the angle the copies bind to.
    NumberAnimation {
        id: rotationAnimator
        target: workGlyph
        property: "rotation"
        onStarted: ApplicationInfo.workingAnimation(true)
        running: workStatus.animating
        onStopped: ApplicationInfo.workingAnimation(false)
        loops: Animation.Infinite
        from: 0
        to: workStatus.variant === 0 ? 360 : 360 * 6
        duration: workStatus.variant === 0 ? 1600 : 2000
        easing.type: workStatus.variant === 0 ? Easing.Linear : Easing.OutInElastic
        easing.amplitude: 1
        easing.period: 0.3
    }
}
