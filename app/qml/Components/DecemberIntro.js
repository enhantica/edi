// SPDX-License-Identifier: BSD-3-Clause
var decemberIntro = (() => {
    const hatDiameter = 49;
    const rollMs = 1200;
    const duration = 1720;
    const filmRate = 24;
    const power = 5;
    const degreesPerRadian = 180 / Math.PI;
    const clamp = value => Math.max(0, Math.min(1, value));
    const smooth = value => value * value * (3 - 2 * value);
    const mix = (from, to, weight) => from + (to - from) * weight;

    function rollDistance(landingLeft, diameter) {
        const minimum = landingLeft + diameter * 1.2;
        const distancePerDegree = filmRate * rollMs / 1000 * (diameter / 2) / (power * degreesPerRadian);
        const frameTurn = 60 * Math.max(1, Math.ceil(minimum / (57 * distancePerDegree))) - 3;
        return frameTurn * distancePerDegree;
    }

    function wheelPose(elapsed, diameter, distance, textGap) {
        const radius = diameter / 2;
        const progress = clamp(elapsed / rollMs);
        const remaining = Math.pow(1 - progress, power);
        const afterStop = Math.max(0, elapsed - rollMs);
        const brakeLoad = smooth(clamp((progress - .43) / .56));
        const forwardRock = brakeLoad * (1 - smooth(clamp(afterStop / 400)));
        const release = clamp(afterStop / 235);
        const squash = .033 * brakeLoad * (1 - smooth(release));
        const spring = .003 * Math.sin(release * Math.PI) * release;
        const scaleX = 1 + squash - spring;
        const scaleY = 1 - squash * .89 + spring * .84;
        const shiftY = radius * (1 - scaleY);
        const framesPerRoll = filmRate * rollMs / 1000;
        const sampled = Math.floor(progress * framesPerRoll) / framesPerRoll;
        const angularRemaining = mix(Math.pow(1 - sampled, power), remaining, smooth(clamp(progress * 2.7)));
        const overshoot = Math.max(0, textGap - diameter * (.02 + .085 / 2)) * forwardRock;
        return {
            x: -remaining * distance + overshoot,
            y: shiftY,
            top: 2 * shiftY,
            scaleX: scaleX,
            scaleY: scaleY,
            turn: (-distance * angularRemaining + overshoot) / radius * degreesPerRadian + 9 * forwardRock,
        };
    }

    const contactShadow = "M-20 6.5 Q-17 9.2 -13 7.7 Q0 5.3 13 7.7 Q17 9.2 20 6.5 L19 8.6 " +
        "Q17 10.4 14 10.2 Q0 7.3 -14 10.2 Q-17 10.4 -19 8.6 Z";
    const cuff = "M-23 -2.08 Q-19 -6.6 -10 -5.6 Q-5 -6.7 0 -6.1 Q10 -6.8 19 -5.1 " +
        "Q25.6 -4.6 25 1 Q24.5 7.3 19 6.9 Q10 5.7 4 6 Q-1 7.3 -6 6.1 " +
        "Q-14 6.7 -21 6.7 Q-26 5.6 -23 -2.08 Z";
    const cuffLight = "M-20 -2.19 Q-10 -4.6 -5 -4.6 M-1 -4.8 Q3 -5.3 7 -4.6 M10 -4.7 Q16 -4.6 21 -4";

    function pomShape() {
        const lobes = 11;
        const radius = 7.4;
        const step = 2 * Math.PI / lobes;
        const point = (angle, distance) => `${Math.cos(angle) * distance} ${Math.sin(angle) * distance}`;
        let outline = `M${point(0, radius * .95)}`;
        for (let lobe = 0; lobe < lobes; ++lobe) {
            const angle = lobe * step;
            const fluff = lobe % 3 === 0 ? 1.16 : 1.08;
            outline += ` Q${point(angle + step / 2, radius * fluff)} ${point(angle + step, radius * .95)}`;
        }
        return outline + " Z";
    }

    function hatPose(elapsed, crownCompression = 0) {
        const progress = clamp(elapsed / rollMs);
        const velocity = Math.pow(1 - progress, power - 1);
        const braking = Math.pow(1 - progress, power - 2);
        const fall = smooth(Math.pow(clamp((elapsed - 205) / 490), 1.2));
        const slip = smooth(clamp((elapsed - 790) / 540));
        const contact = clamp((elapsed - (205 + 490 * .85)) / 250);
        const tipX = mix(-32, -34.4, fall) - 31 * velocity - 8 * braking;
        const tipY = -12 + 21 * fall - 1.1 * Math.pow(Math.sin(contact * Math.PI), 2);
        const curl = 21 * fall;
        const rise = 22 - 7 * velocity - 2 * braking - 2 * slip - crownCompression;
        const peak = -1 - 12 * velocity - 4 * braking;
        const hanging = smooth(clamp((tipY + 10) / 14));
        const tuck = mix(-14 - 4 * velocity, -20.6, hanging);
        const tuckY = mix(-rise * .56, -2, hanging);
        const leftControlY = mix(-rise * .52, -1, hanging);
        const upperX = tipX + (peak - tipX) * .27;
        const upperY = tipY - 7 - curl * .34;
        const lowerX = tipX + (tuck - tipX) * .45;
        const lowerY = tipY + 2.8 - curl * .28;
        const tail = `C${lowerX} ${lowerY} ${tipX + 5} ${tipY + 4.6} ${tipX} ${tipY + 2.8}`;
        return {
            x: -3 * slip,
            y: 5 + 2.4 * slip,
            tilt: -7.5 * slip,
            pomX: tipX - .8,
            pomY: tipY,
            cuff: cuff,
            cuffLight: cuffLight,
            cap: `M-22 0 Q-21 ${leftControlY} ${tuck} ${tuckY} ${tail}
                  Q${tipX - 3} ${tipY + .2} ${tipX} ${tipY - 3.1}
                  C${upperX} ${upperY} ${peak - 12} ${-rise - 2.4} ${peak} ${-rise}
                  C11 ${-rise + .1} 18 ${-rise * .42} 22 0 Z`,
            fold: `M-21 -1 Q-21 ${leftControlY} ${tuck} ${tuckY} ${tail}
                   C${tipX + 7} ${tipY - 1.2 - curl * .18} ${tuck - 4} ${-rise * .74} ${peak - 2} ${-rise * .62}
                   Q${tuck + 2} ${-rise * .40} ${tuck + 2} -1 Z`,
            glint: `M${upperX} ${upperY + 1.1} Q${peak - 12} ${-rise - .3} ${peak - 2} ${-rise + 2.5}
                    Q9 ${-rise + 2.1} 12 ${-rise * .68}`,
        };
    }

    function pulse(time, start, peak, end) {
        return smooth(clamp((time - start) / (peak - start))) * (1 - smooth(clamp((time - peak) / (end - peak))));
    }

    function idleHatPose(time) {
        const tilt = -7.5 - 8 * pulse(time, 65, 430, 1110) + 1.2 * pulse(time, 950, 1140, 1490);
        const angle = tilt * Math.PI / 180;
        const radius = hatDiameter / 2;
        const seat = radius - 7.4;
        const flex = 2.65 * pulse(time, 135, 480, 860) - 0.65 * pulse(time, 825, 960, 1225);
        const crownCompression = 0.75 * pulse(time, 280, 525, 875);
        const pose = hatPose(duration, crownCompression);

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

    return {
        duration: duration, hatDiameter: hatDiameter, rollDistance: rollDistance, wheelPose: wheelPose, hatPose: hatPose,
        idleHatPose: idleHatPose, contactShadow: contactShadow, pom: pomShape(),
    };
})();
