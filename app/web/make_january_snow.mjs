// SPDX-License-Identifier: BSD-3-Clause
// Records January's snow (ADR-0117) into app/qml/Components/JanuarySnowFrames.js: the logo rolls through a short patch
// of snow, pushes up a bank and throws a few flakes that fall back at once. The app, the start page and the website
// only play what is recorded here. Run again after a change to the numbers below:
//     node app/web/make_january_snow.mjs
// Lengths are hundredths of the mark's diameter, the origin is the mark's top left corner at rest.
import { writeFileSync } from "node:fs";

const from = -40, width = 240;            // the columns simulated, one unit each
const first = -30, columns = 107;         // the columns recorded, two units apart
const ground = 100, radius = 50, sink = 1.2;
const travel = 430, rollFrom = 0.45, stop = 1.65;  // the mark's way, and when it starts and stops, in seconds
const start = 0.8, moved = 2.05, rest = 5;  // the first recorded moment, the last moving one, and when all lies still
const step = 1 / 240, frameTime = 0.025;

const clamp = value => Math.max(0, Math.min(1, value));
const smooth = value => { const v = clamp(value); return v * v * (3 - 2 * v); };
const random = (seed => () => ((seed = Math.imul(seed ^ seed >>> 15, 2246822519) + 0x9e3779b9 | 0) >>> 0) / 4294967296)(80);

function markAt(time) {
    const elapsed = (time - rollFrom) * 1000;
    const progress = clamp(elapsed / 1200);
    const rock = smooth((progress - .43) / .56) * (1 - smooth(Math.max(0, elapsed - 1200) / 400));
    return 50 - Math.pow(1 - progress, 5) * travel + 4 * rock;
}

const waves = Array.from({ length: 7 }, (_, k) => [.018 * 1.55 ** k, random() * 7, .75 ** k]);
const wave = x => waves.reduce((sum, [pitch, phase, size]) => sum + size * Math.sin(x * pitch + phase), 0) * .45;
const ends = x => x <= -22 || x >= 178 ? 0 : smooth((x + 22) / 30) ** .62 * smooth((178 - x) / 46) ** .62;
const column = x => x + from;
// The wave was drawn on a wider picture, whose left edge lay 160 units further left.
const back = Float32Array.from({ length: width }, (_, i) => Math.max(0, (7.5 + wave(column(i) + 160) * 1.4) * ends(column(i))));
const front = Float32Array.from({ length: width }, (_, i) => Math.max(0, (4 + wave(column(i) + 460) * 1.1) * ends(column(i))));

const flakes = [], flying = [];
function throwFlake(time, x, y, vx, vy, size, inFront) {
    const drag = size < .75 ? 2.6 + random() * 1.4 : size < 1.2 ? 2.2 : .7;
    const flake = { time, x0: x, y0: y, vx0: vx, vy0: vy, x, y, vx, vy, size, inFront, drag };
    flakes.push(flake);
    flying.push(flake);
}
function level(heights, steepest) {
    for (let i = 1; i < width; ++i) {
        const difference = heights[i] - heights[i - 1];
        const excess = (Math.abs(difference) - steepest) * .3 * Math.sign(difference);
        if (Math.abs(difference) > steepest) {
            heights[i] -= excess;
            heights[i - 1] += excess;
        }
    }
}

let time = 0, lastMark = markAt(0);
function advance() {
    time += step;
    const mark = markAt(time), speed = Math.max(0, (mark - lastMark) / step);
    lastMark = mark;
    const under = x => radius - Math.sqrt(Math.max(0, radius * radius - (x - mark) ** 2));
    let pushed = 0, left = 0;
    for (let x = Math.max(from, Math.ceil(mark - radius + 1)); x <= Math.min(from + width - 1, Math.floor(mark + radius - 1)); ++x) {
        const most = under(x) + sink, i = x - from;
        if (back[i] > most) {
            if (x - mark > -6) pushed += back[i] - most;
            else left += back[i] - most;
            back[i] = most;
        }
    }
    const foot = way => {
        let x = Math.round(mark);
        while (x > from + 1 && x < from + width - 2 && Math.abs(x - mark) < radius - 2 && back[x - from] >= under(x) - .05) x += way;
        return x;
    };
    if (pushed > 0) {
        const x = foot(1), share = clamp(speed / 320);
        for (let d = 0; d < 14; ++d)
            if (x + d < from + width) back[x + d - from] += pushed * (1 - share * .58) * (.14 - d * .0097) * 1.05;
        let count = pushed * share * .9 * 2.1;
        count = Math.floor(count) + (random() < count % 1 ? 1 : 0);
        for (let i = 0; i < Math.min(count, 46); ++i) {
            const fine = random() < .35, size = fine ? .35 + random() * .4 : .8 + random() ** 2 * 1.5;
            const along = Math.min(speed, 620), lift = random();
            throwFlake(time, x + random() * 8 - 4, ground - back[x - from] - random() * 3,
                along * (.05 + .42 * lift * lift) + (random() - .45) * 70,
                -(35 + random() * (fine ? 190 : 125)) * .9 * (.35 + .65 * clamp(along / 260)), size, random() < .5);
        }
    }
    if (left > 0) {
        const x = foot(-1);
        for (let d = 0; d < 8; ++d) if (x - d > from) back[x - d - from] += left * .125;
    }
    if (speed > 40)
        for (let x = Math.max(from, Math.floor(mark - 16)); x < mark + 20 && x < from + width; ++x)
            if (front[x - from] > 1.5 && random() < .035) {
                front[x - from] -= .12;
                throwFlake(time, x, ground - front[x - from], speed * .12 * random(), -30 - random() * 80 * .9, .4 + random() * .8, true);
            }
    for (let i = flying.length; i--;) {
        const flake = flying[i], slow = Math.exp(-flake.drag * step);
        flake.vy += (flake.size < .75 ? 380 : 420) * step;
        flake.vx *= slow;
        flake.vy *= slow;
        flake.x += flake.vx * step;
        flake.y += flake.vy * step;
        flake.end = time;
        const heights = flake.inFront ? front : back, x = Math.floor(flake.x);
        if (flake.y < ground - (heights[x - from] ?? 0)) continue;
        [.12, .24, .28, .24, .12].forEach((part, d) => {
            const at = x + d - 2 - from;
            if (at >= 0 && at < width) heights[at] += part * flake.size ** 2 * .5 * Math.min(1, ends(flake.x) * 1.2);
        });
        flying.splice(i, 1);
    }
    for (let k = 0; k < 3; ++k) {
        level(back, .62);
        level(front, .5);
    }
}

// One character holds a number from 0 to 90: the printable ASCII from "#", without the backslash.
const digit = value => {
    const code = 35 + Math.max(0, Math.min(90, Math.round(value)));
    return String.fromCharCode(code < 92 ? code : code + 1);
};
const share = (value, low, high) => digit((value - low) / (high - low) * 90);
const soft = heights => Array.from({ length: columns }, (_, c) => {
    const i = first + 2 * c - from;
    return [1, 2, 3, 4, 3, 2, 1].reduce((sum, weight, d) => sum + weight * heights[i + d - 3], 0) / 16;
});
const coarse = heights => soft(heights).map(height => digit(height * 2.9)).join("");
const fine = heights => soft(heights).map(height => {
    const value = Math.round(height * 200);
    return digit(Math.floor(value / 91)) + digit(value % 91);
}).join("");

const frames = [];
for (let n = 0; start + n * frameTime < moved + .001; ++n) {
    while (time < start + n * frameTime - step / 2) advance();
    frames.push(coarse(back) + coarse(front));
}
while (time < rest) advance();
const thrown = flakes.filter(flake => flake.end - flake.time > .03).map(flake =>
    share(flake.time, start, stop) + share(flake.end - flake.time, 0, .9) + share(flake.x0, -30, 110) + share(flake.y0, 55, 100) +
    share(flake.vx0, -40, 210) + share(flake.vy0, -210, 0) + share(flake.size, .3, 2.4) + share(flake.drag, .6, 4.1) + (flake.inFront ? "1" : "0")).join("");

const lines = text => text.match(/.{1,108}/gs).map(line => `        "${line}"`).join(" +\n");
writeFileSync(new URL("../qml/Components/JanuarySnowFrames.js", import.meta.url), `// SPDX-License-Identifier: BSD-3-Clause
// Written by app/web/make_january_snow.mjs, which says what it holds; JanuarySnow.js reads it.
var januarySnowFrames = {
    count: ${frames.length},
    columns: ${columns},
    moving:
${lines(frames.join(""))},
    rest:
${lines(fine(back) + fine(front))},
    flakes:
${lines(thrown)},
};
`);
console.log(`${frames.length} frames, ${thrown.length / 9} flakes`);
