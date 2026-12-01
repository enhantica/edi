// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

DecemberHat {
    id: idleHat

    required property real cycleElapsed

    seated: true
    pose: idleHat.motion.idleHatPose(idleHat.cycleElapsed)
}
