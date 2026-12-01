// SPDX-License-Identifier: BSD-3-Clause
var decemberIntro = (() => {
    const hatDiameter = 49;
    const hatRadius = hatDiameter / 2;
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

    const contactShadow = "M-10 6.9 Q0 5.7 13 7.7 Q17 9.2 20 6.5 L19 8.6 " +
        "Q17 10.4 14 10.2 Q0 7.3 -10 6.9 Z";

    function brimPose(flex) {
        // The ends curve down over the blue rim as the band wraps around the mark.
        return {
            cuff: `M${-24.4 + flex * .43} ${-1.5 + flex * .7}
                Q-21.8 ${-6.5 + flex * .87} -13.1 ${-6.1 + flex * .64} Q0 ${-7.5 + flex * .25} 14.55 ${-6 - flex * .23}
                Q22.65 ${-5.6 - flex * .24} 26.35 -1.55 Q29.05 1.65 27.15 7.25
                Q25.55 11.85 20.6 9.85 Q8 5.85 0 6.05 Q-9 ${5.85 + flex * .14} -20 ${9.7 + flex * .18}
                Q${-24.65 + flex * .28} 11.6 ${-26.45 + flex * .6} 7
                Q${-28.3 + flex * .6} 2.8 ${-24.4 + flex * .43} ${-1.5 + flex * .7}Z`,
            cuffLight: `M${-21.4 + flex * .4} ${-2.6 + flex * .63} Q-18.2 ${-5.2 + flex * .81} -13.1 ${-5 + flex * .63}
                M-8 ${-5.1 + flex * .6} Q-2 ${-6 + flex * .45} 4 ${-5.7 + flex * .21}
                M7 -5.6 Q15.35 ${-5.4 - flex * .2} 21.95 -3`,
        };
    }

    const restingBrim = brimPose(0);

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

    function hatPose(elapsed, crownCompression = 0, cuffFlex = 0) {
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
        const brim = cuffFlex === 0 ? restingBrim : brimPose(cuffFlex);
        return {
            x: hatRadius - 3 * slip,
            y: 5 + 2.4 * slip,
            tilt: -7.5 * slip,
            pomX: tipX - .8,
            pomY: tipY,
            cuff: brim.cuff,
            cuffLight: brim.cuffLight,
            cap: `M-23 0 Q-22 ${leftControlY} ${tuck} ${tuckY} ${tail}
                  Q${tipX - 3} ${tipY + .2} ${tipX} ${tipY - 3.1}
                  C${upperX} ${upperY} ${peak - 12} ${-rise - 2.4} ${peak} ${-rise}
                  C11 ${-rise + .1} 19 ${-rise * .42} 23 0 Z`,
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
        const tilt = -8 * pulse(time, 65, 430, 1110) + 1.2 * pulse(time, 950, 1140, 1490);
        const angle = tilt / degreesPerRadian;
        const flex = 2.65 * pulse(time, 135, 480, 860) - 0.65 * pulse(time, 825, 960, 1225);
        const crownCompression = 0.75 * pulse(time, 280, 525, 875);
        const pose = hatPose(duration, crownCompression, flex);

        // Rotate the intro's settled pose around the mark's centre so both use the same seat.
        const x = pose.x - hatRadius;
        const y = pose.y - hatRadius;
        const sine = Math.sin(angle);
        const cosineOffset = Math.cos(angle) - 1;
        pose.x += x * cosineOffset - y * sine;
        pose.y += x * sine + y * cosineOffset;
        pose.tilt += tilt;
        return pose;
    }

    return {
        duration: duration, hatDiameter: hatDiameter, rollDistance: rollDistance, wheelPose: wheelPose, hatPose: hatPose,
        idleHatPose: idleHatPose, contactShadow: contactShadow, pom: pomShape(),
    };
})();
