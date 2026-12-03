// SPDX-License-Identifier: BSD-3-Clause
import QtQuick

import edi.app

// How a bar that asks for attention comes in (owner, 2026-12-02): once, a short slide up from below with a small
// spring past its place and back, and a fade in. When the system asks for reduced motion it only appears.
ParallelAnimation {
    id: entrance

    // The bar, and the Translate in its transform that the slide moves.
    required property Item target
    required property Translate lift

    function play() {
        if (ApplicationInfo.reducedMotion()) {
            entrance.stop();
            lift.y = 0;
            target.opacity = 1;
            return;
        }
        entrance.restart();
    }

    NumberAnimation {
        target: entrance.lift
        property: "y"
        from: entrance.target.height
        to: 0
        duration: 500
        easing.type: Easing.OutBack
        easing.overshoot: 1.4
    }
    NumberAnimation {
        target: entrance.target
        property: "opacity"
        from: 0
        to: 1
        duration: 250
        easing.type: Easing.OutQuad
    }
}
