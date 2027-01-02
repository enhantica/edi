// SPDX-License-Identifier: BSD-3-Clause
// January's snow around the logo (ADR-0117), drawn from its recorded frames (JanuarySnowFrames.js) with the canvas
// calls a page and Qt Quick share, so the app, the start page and the website show one picture.
// Lengths are hundredths of the mark's diameter; the origin is the mark's top left corner at rest.
var januarySnow = frames => {
    const bounds = { left: -32, top: 50, width: 216, height: 54 };
    const duration = 2200;  // ms, the roll and the snow coming to rest
    const rollMs = 1200;
    const recordedTravel = 4.3;  // the recorded roll's length in diameters
    const rollStart = 0.45;  // of the recorded roll, in seconds
    const firstFrame = 0.8;
    const frameTime = 0.025;
    const lastFrame = firstFrame + (frames.count - 1) * frameTime;
    const atRest = rollStart + duration / 1000;
    const firstColumn = -30;
    const line = 103;  // the straight lower edge
    const columns = frames.columns;

    const clamp = value => Math.max(0, Math.min(1, value));
    const smooth = value => {
        const v = clamp(value);
        return v * v * (3 - 2 * v);
    };
    const digit = (text, at) => {
        const code = text.charCodeAt(at);
        return (code > 92 ? code - 1 : code) - 35;
    };
    const share = (text, at, low, high) => low + digit(text, at) / 90 * (high - low);

    const moving = (frame, i) => digit(frames.moving, frame * 2 * columns + i) / 2.9;

    // Read from the text when the snow is first drawn.
    let parts = null;
    function read() {
        const rest = Array.from({ length: 2 * columns }, (_, i) =>
            (digit(frames.rest, 2 * i) * 91 + digit(frames.rest, 2 * i + 1)) / 200);
        const flakes = Array.from({ length: frames.flakes.length / 9 }, (_, n) => {
            const at = 9 * n, text = frames.flakes;
            return {
                time: share(text, at, rollStart + 0.35, rollStart + 1.2),
                life: share(text, at + 1, 0, 0.9),
                x: share(text, at + 2, -30, 110),
                y: share(text, at + 3, 55, 100),
                vx: share(text, at + 4, -40, 210),
                vy: share(text, at + 5, -210, 0),
                size: share(text, at + 6, 0.3, 2.4),
                drag: share(text, at + 7, 0.6, 4.1),
                front: text.charAt(at + 8) === "1",
            };
        });
        const grains = (() => {
            let seed = 77;
            const random = () => {
                seed = Math.imul(seed ^ seed >>> 15, 2246822519) + 0x9e3779b9 | 0;
                return (seed >>> 0) / 4294967296;
            };
            return Array.from({ length: 900 }, () => ({
                x: random() * 640 - 160, depth: Math.pow(random(), 1.5) * 16 + 0.8, size: 0.35 + random() * 0.5, tone: random(),
            })).filter(grain => grain.x > firstColumn && grain.x < firstColumn + 2 * columns - 2);
        })();
        return { rest: rest, flakes: flakes, grains: grains };
    }

    // The recorded moment at `elapsed` ms of a roll `distance` diameters long. A longer roll passes the snow faster, and
    // its braking curve makes that one constant factor until the mark stands.
    function recordedTime(elapsed, distance) {
        const faster = Math.pow(distance / recordedTravel, 0.2);
        const early = Math.min(0, elapsed - rollMs) * faster;
        return Math.min(atRest, rollStart + (rollMs + early + Math.max(0, elapsed - rollMs)) / 1000);
    }

    function heightsAt(time, layer) {
        const offset = layer * columns;
        const at = clamp((time - firstFrame) / (lastFrame - firstFrame)) * (frames.count - 1);
        const frame = Math.min(frames.count - 2, Math.floor(at));
        const part = at - frame;
        const settled = smooth((time - lastFrame) / (atRest - lastFrame));
        return Array.from({ length: columns }, (_, c) => {
            const i = offset + c;
            if (settled === 1) return parts.rest[i];
            const now = moving(frame, i) * (1 - part) + moving(frame + 1, i) * part;
            return now + (parts.rest[i] - now) * settled;
        });
    }

    const surface = height => line - height - 3 * smooth(height / 5);

    function drawBank(context, heights, dark, front) {
        let a = 0;
        let b = columns - 1;
        while (a < b && heights[a] < 0.25) ++a;
        while (b > a && heights[b] < 0.25) --b;
        if (b - a < 10) return;
        const xAt = c => firstColumn + 2 * c;
        const outline = () => {
            context.beginPath();
            context.moveTo(xAt(a), line);
            for (let c = a; c <= b; ++c) context.lineTo(xAt(c), surface(heights[c]));
            context.lineTo(xAt(b), line);
        };
        const body = context.createLinearGradient(0, 100 - Math.max.apply(null, heights), 0, line);
        if (dark) {
            body.addColorStop(0, front ? "#f3fafe" : "#dcebf4");
            body.addColorStop(1, front ? "#b4cedd" : "#9dbccd");
        } else {
            body.addColorStop(0, "#ffffff");
            body.addColorStop(0.45, front ? "#f8fcfe" : "#eef6fa");
            body.addColorStop(1, front ? "#cfe2ec" : "#c3dae6");
        }
        context.save();
        outline();
        context.closePath();
        context.fillStyle = body;
        context.fill();
        context.clip();
        // Light from the upper left: slopes turned away from it lie in a soft blue shade.
        for (let c = a; c < b; ++c) {
            const slope = (heights[Math.min(columns - 1, c + 2)] - heights[Math.max(0, c - 2)]) / 8;
            const strength = clamp(0.04 - slope * 0.9) * (dark ? 0.42 : 0.5);
            if (strength < 0.02) continue;
            const top = surface(heights[c]);
            const depth = Math.min(heights[c] + 4, 15);
            const shade = context.createLinearGradient(0, top, 0, top + depth);
            shade.addColorStop(0, `rgba(92, 148, 180, ${strength})`);
            shade.addColorStop(1, "rgba(92, 148, 180, 0)");
            context.fillStyle = shade;
            context.fillRect(xAt(c) - 0.2, top - 1, 2.4, depth + 1);
        }
        for (const grain of parts.grains) {
            const at = (grain.x - firstColumn) / 2;
            const c = Math.floor(at);
            const height = heights[c] + (heights[c + 1] - heights[c]) * (at - c);
            if (height <= grain.depth * 0.6) continue;
            context.fillStyle = grain.tone > 0.6 ? "rgba(255, 255, 255, 0.95)" : `rgba(104, 158, 188, ${0.16 + grain.tone * 0.3})`;
            context.fillRect(grain.x, surface(height) + grain.depth, grain.size, grain.size);
        }
        context.restore();
        outline();
        context.lineWidth = 0.55;
        context.strokeStyle = dark ? "rgba(255, 255, 255, 0.55)" : "rgba(128, 176, 202, 0.62)";
        context.stroke();
    }

    const flakeFill = (size, dark) => dark ? "rgba(232, 244, 251, 0.9)" : size < 0.8 ? "rgba(126, 172, 197, 0.62)" : "#ffffff";
    const flakeEdge = (size, dark) => dark || size < 0.8 ? "" : "rgba(112, 165, 194, 0.8)";

    // The few flakes a turning mark throws up at its foot, behind the front snow, into which they fall back at once.
    // Each goes, in a small arc, to the side the mark's foot is running as Qt's elastic turn swings to and fro.
    // `loading` and `home` are its start as a share of the two turns: the loading logo turns clockwise, so its foot runs
    // left first, and it is also fast at its end; Home's spin is the fast start alone, slower and the other way round.
    const thrown = [
        { loading: 0.919, home: 0.004, x: 36, vx: -62, vy: 104, size: 2.0 },
        { loading: 0.931, home: 0.022, x: 30, vx: -50, vy: 86, size: 1.5 },
        { loading: 0.946, home: 0.044, x: 40, vx: -70, vy: 112, size: 1.7 },
        { loading: 0.9625, home: 0.064, x: 27, vx: -44, vy: 74, size: 1.9 },
        { loading: 0.046, home: 0.142, x: 63, vx: 54, vy: 108, size: 2.0 },
        { loading: 0.058, home: 0.166, x: 69, vx: 46, vy: 90, size: 1.5 },
        { loading: 0.073, home: 0.196, x: 60, vx: 58, vy: 98, size: 1.8 },
        { loading: 0.131, home: 0.31, x: 33, vx: -44, vy: 76, size: 1.6 },
        { loading: 0.845, x: 66, vx: 42, vy: 78, size: 1.7 },
    ];
    const pull = 420;  // per second squared
    const thrownFrom = 99;
    function turnFlakes(duration, loading) {
        return thrown.filter(one => loading || one.home !== undefined).map(one => {
            const x = loading ? one.x : 100 - one.x;
            const vx = loading ? one.vx : -one.vx;
            return {
                start: (loading ? one.loading : one.home) * duration, life: 2 * one.vy / pull * 1000, size: one.size,
                // Where it is `age` ms after its start.
                place: age => ({ x: x + vx * age / 1000, y: thrownFrom - one.vy * age / 1000 + pull / 2 * age * age / 1e6 }),
            };
        });
    }

    function drawFlake(context, x, y, size, dark) {
        context.beginPath();
        context.arc(x, y, size, 0, 2 * Math.PI);
        context.fillStyle = flakeFill(size, dark);
        context.fill();
        const edge = flakeEdge(size, dark);
        if (edge === "") return;
        context.lineWidth = 0.35;
        context.strokeStyle = edge;
        context.stroke();
    }

    function drawFlakes(context, time, dark, front) {
        for (const flake of parts.flakes) {
            const age = time - flake.time;
            if (flake.front !== front || age < 0 || age > flake.life) continue;
            const slowed = (1 - Math.exp(-flake.drag * age)) / flake.drag;
            const fall = (flake.size < 0.75 ? 380 : 420) / flake.drag;
            drawFlake(context, flake.x + flake.vx * slowed, flake.y + fall * age + (flake.vy - fall) * slowed, flake.size, dark);
        }
    }

    // The mark stands in the snow: its foot is a little darker.
    function drawFoot(context, markShift, strength) {
        const shade = context.createLinearGradient(0, 74, 0, 100);
        shade.addColorStop(0, "rgba(0, 58, 92, 0)");
        shade.addColorStop(1, `rgba(0, 58, 92, ${0.26 * strength})`);
        context.beginPath();
        context.arc(50 + markShift, 50, 50, 0.5, Math.PI - 0.5);
        context.closePath();
        context.fillStyle = shade;
        context.fill();
    }

    // Draws the snow in front of the mark, or behind it, at a recorded moment. The context's origin and unit are the
    // ones above; `markShift` is how far the mark is from its place.
    function paint(context, time, front, dark, markShift) {
        if (parts === null) parts = read();
        if (front) drawFoot(context, markShift || 0, smooth((time - firstFrame) / 0.25));
        drawBank(context, heightsAt(time, front ? 1 : 0), dark, front);
        if (time < lastFrame) drawFlakes(context, time, dark, front);
    }

    return {
        bounds: bounds, duration: duration, firstMove: firstFrame, lastMove: lastFrame, atRest: atRest,
        recordedTime: recordedTime, paint: paint,
        turnFlakes: turnFlakes, drawFlake: drawFlake, flakeFill: flakeFill, flakeEdge: flakeEdge,
    };
};
