// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

// The turn every working icon of the assistant makes, whichever icon it is. A GUI-thread animation, since a
// render-thread animator would not report the angle the indicators copy.
NumberAnimation {
    property: "rotation"
    loops: Animation.Infinite
    from: 0
    to: 360 * 6
    duration: 2000
    easing.type: Easing.OutInElastic
    easing.amplitude: 1
    easing.period: 0.3
}
