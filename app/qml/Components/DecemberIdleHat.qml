// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick

DecemberHat {
    id: idleHat

    required property real cycleElapsed

    seated: true
    pose: idleHat.idlePose(idleHat.cycleElapsed)

    function ramp(time, from, to) {
        const progress = Math.max(0, Math.min(1, (time - from) / (to - from)));
        return progress * progress * (3 - 2 * progress);
    }

    function pulse(time, start, peak, end) {
        return ramp(time, start, peak) * (1 - ramp(time, peak, end));
    }

    function idlePose(time) {
        const tilt = -7.5 - 8 * pulse(time, 65, 430, 1110) + 1.2 * pulse(time, 950, 1140, 1490);
        const angle = tilt * Math.PI / 180;
        const radius = motion.hatDiameter / 2;
        const seat = radius - 7.4;
        const flex = 2.65 * pulse(time, 135, 480, 860) - 0.65 * pulse(time, 825, 960, 1225);
        const crownCompression = 0.75 * pulse(time, 280, 525, 875);
        const pose = motion.hatPose(motion.duration, crownCompression);

        // The brim follows the tangent to the mark as it slips along the rim.
        pose.x = radius + seat * Math.sin(angle);
        pose.y = radius - seat * Math.cos(angle);
        pose.tilt = tilt;
        pose.cuff = `M${-23 + flex * .43} ${-1.5 + flex * .7}
            Q-20 ${-6.5 + flex * .87} -12 ${-6.1 + flex * .64} Q0 ${-7.5 + flex * .25} 13 ${-6.1 - flex * .23}
            Q20 ${-5.8 - flex * .24} 23.7 -1.8 Q26 1.4 23.5 6
            Q21.5 9.1 17.8 7.5 Q8 5.3 0 5.5 Q-9 ${5.3 + flex * .14} -18 ${7.5 + flex * .18}
            Q${-22 + flex * .28} 8.9 ${-24 + flex * .6} 6 Q${-25.3 + flex * .6} 2.8 ${-23 + flex * .43} ${-1.5 + flex * .7}Z`;
        pose.cuffLight = `M${-20 + flex * .4} ${-2.6 + flex * .63} Q-17 ${-5.2 + flex * .81} -12 ${-5 + flex * .63}
            M-8 ${-5.1 + flex * .6} Q-2 ${-6 + flex * .45} 4 ${-5.7 + flex * .21}
            M7 -5.6 Q15 ${-5.5 - flex * .2} 20 -3.2`;
        return pose;
    }
}
