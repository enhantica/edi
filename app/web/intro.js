// SPDX-License-Identifier: BSD-3-Clause
// The start page's intro, the same as the desktop app's (app/qml/Components/HomeIntro.qml; the owner,
// 2026-11-14): "Making diffraction data analysis easy" fades in and holds, the other words fade out,
// "easy" and "diffraction" move to their places in the logo ("easy" turning Regular on the way), and
// the mark rolls in from beyond the left edge and brakes hard. It plays while the app downloads and
// starts, in full on every load until it is disabled (the owner, 2026-11-17). If the app is ready first, the page
// fades out once the intro ends; if the intro ends first, the mark keeps turning as the splash does until the app is
// ready. Skip and Disable are always shown: Skip is disabled until the app is ready and then fades the page out;
// Disable turns the intro off for later loads (the app's Preferences, Intro animation, read and write the same stored
// value) and leaves the splash alone. The app starts only once the intro's animations run (`ready`): a reload takes the
// app from the browser's cache and keeps the page busy at once, and animations not started by then stood still on
// their first frame, an empty page.
//
// Every motion is a Web Animations transform or opacity, so the browser's compositor keeps drawing it
// while the page's main thread is busy starting the app (see make_logo.py). Each element has one animation per property,
// its whole course in the keyframes, so no browser has to choose between two: words with two did not fade in in Safari.
// A page driven by a test tool, opened with ?intro=0, or asking for reduced motion shows the splash only; ?intro=1
// plays the intro under a test tool too.
(() => {
  "use strict";
  const KEY = "edi.introAnimation";
  const loading = document.getElementById("loading");
  const splash = document.getElementById("splash");
  const status = document.getElementById("status");
  let loaded = false;
  let ended = false;
  let leaving = false;
  let layer = null;
  let skip = null;
  const animations = [];
  const outExpo = "cubic-bezier(0.16, 1, 0.3, 1)";
  const data = window.ediIntroWords;
  const season = typeof homeSeasons === "undefined" ? null : homeSeasons.forDay(homeSeasons.browserDay());
  const haveHat = typeof decemberIntro !== "undefined" && typeof decemberHatSvg !== "undefined";
  const snow = typeof januarySnow === "undefined" || typeof januarySnowFrames === "undefined" ||
    typeof decemberIntro === "undefined" ? null : januarySnow(januarySnowFrames);
  const dark = document.documentElement.dataset.scheme === "dark";
  const asked = new URLSearchParams(location.search).get("intro");

  if (season?.idle === "cuff-flex" && haveHat && data) {
    const hat = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    hat.setAttribute("viewBox", `0 0 ${data.width} ${data.frame}`);
    hat.setAttribute("aria-hidden", "true");
    hat.classList.add("splash-hat");
    hat.innerHTML = decemberHatSvg.resting(decemberIntro, "splash-hat", 0, 0, data.frame);
    splash.appendChild(hat);
  }

  // January's snow in front of the mark or behind it, at the given moments, each drawn once into its own tile.
  // `unit` is a hundredth of the mark's diameter in pixels.
  function snowTiles(moments, front, unit) {
    const columns = Math.min(8, moments.length);
    const ratio = window.devicePixelRatio || 1;
    const width = Math.ceil(snow.bounds.width * unit);
    const height = Math.ceil(snow.bounds.height * unit);
    const tileWidth = Math.ceil(width * ratio);
    const tileHeight = Math.ceil(height * ratio);
    const canvas = document.createElement("canvas");
    canvas.width = tileWidth * columns;
    canvas.height = tileHeight * Math.ceil(moments.length / columns);
    canvas.style.cssText = `position: absolute; left: 0; top: 0; will-change: transform;
      width: ${canvas.width / ratio}px; height: ${canvas.height / ratio}px`;
    const context = canvas.getContext("2d");
    moments.forEach(({ time, markShift }, index) => {
      context.save();
      context.translate(index % columns * tileWidth, Math.floor(index / columns) * tileHeight);
      context.beginPath();
      context.rect(0, 0, tileWidth, tileHeight);
      context.clip();
      context.scale(unit * ratio, unit * ratio);
      context.translate(-snow.bounds.left, -snow.bounds.top);
      snow.paint(context, time, front, dark, markShift);
      context.restore();
    });
    return { canvas, width, height, columns, stepX: tileWidth / ratio, stepY: tileHeight / ratio };
  }

  // While the mark turns, each turn throws a few flakes up at its foot. Their animations run on the mark's own clock:
  // both start in this one step, so the same frame starts them. A mark that stands still throws none.
  let frontSnow = null;
  let thrown = [];
  function dropFlakes() {
    thrown.forEach((flake) => flake.remove());
    thrown = [];
  }
  function turnMark() {
    const mark = splash.querySelector(".mark");
    mark.style.animation = "none";
    void mark.offsetWidth;  // the turn starts again
    mark.style.animation = "";
    dropFlakes();
    const turn = mark.getAnimations()[0];
    if (frontSnow === null || !turn || (navigator.webdriver && asked !== "1")) return;
    const duration = turn.effect.getTiming().duration;
    const unit = splash.getBoundingClientRect().width * data.frame / data.width / 100;
    for (const { start, life, size, place } of snow.turnFlakes(duration, true)) {
      const half = size + 0.5;  // its edge included
      const ratio = window.devicePixelRatio || 1;
      const flake = document.createElement("canvas");
      flake.width = flake.height = Math.ceil(2 * half * unit * ratio);
      flake.style.cssText = `position: absolute; left: 0; top: 0; opacity: 0; will-change: transform, opacity;
        width: ${flake.width / ratio}px; height: ${flake.width / ratio}px; pointer-events: none`;
      flake.setAttribute("aria-hidden", "true");
      const context = flake.getContext("2d");
      context.scale(unit * ratio, unit * ratio);
      snow.drawFlake(context, half, half, size, dark);
      const steps = Array.from({ length: 17 }, (_, i) => {
        const { x, y } = place(life * i / 16);
        return { offset: life / duration * i / 16, opacity: 1,
          transform: `translate(${(x - half) * unit}px, ${(y - half) * unit}px)` };
      });
      const { offset, transform } = steps.at(-1);
      frontSnow.before(flake);
      flake.animate([...steps, { offset, opacity: 0, transform }, { offset: 1, opacity: 0, transform }],
        { duration, delay: start, iterations: Infinity });
      thrown.push(flake);
    }
  }

  if (season?.idle === "snow-bank" && snow && data) {
    const unit = splash.getBoundingClientRect().width * data.frame / data.width / 100;
    for (const front of [false, true]) {
      const { canvas } = snowTiles([{ time: snow.atRest, markShift: 0 }], front, unit);
      canvas.style.left = `${snow.bounds.left * unit}px`;
      canvas.style.top = `${snow.bounds.top * unit}px`;
      canvas.style.pointerEvents = "none";
      canvas.setAttribute("aria-hidden", "true");
      if (front) splash.append(frontSnow = canvas);
      else splash.prepend(canvas);
    }
  }

  function stored() {
    try {
      return localStorage.getItem(KEY) !== "off";
    } catch (e) {
      return true;
    }
  }
  function store(on) {
    try {
      if (on) localStorage.removeItem(KEY);
      else localStorage.setItem(KEY, "off");
    } catch (e) {
      // no storage: the choice lasts for this page only
    }
  }

  // Where Home's wordmark lies, once the app has laid it out (app_info.cpp reports it).
  let home = null;
  let homeHeard = null;
  let handoff = 0;
  let glide = [];
  let fade = null;
  const restingTransforms = new Map();
  window.addEventListener("resize", () => {
    home = null;
    if (leaving && loading.style.display !== "none") alignAndFade();
  });

  // Keep the frame already shown when a resize invalidates the target or interrupts the fade.
  function stopHandoff() {
    homeHeard?.();
    for (const [element, animation] of glide) {
      element.style.transform = getComputedStyle(element).transform;
      animation.cancel();
    }
    glide = [];
    if (fade !== null) {
      loading.style.opacity = getComputedStyle(loading).opacity;
      fade.cancel();
      fade = null;
    }
  }

  async function alignAndFade() {
    const turn = ++handoff;
    stopHandoff();
    if (home === null) {
      await new Promise((resolve) => {
        const timer = setTimeout(finish, 1000);
        function finish() {
          clearTimeout(timer);
          homeHeard = null;
          resolve();
        }
        homeHeard = finish;
      });
    }
    if (turn !== handoff) return;
    if (home !== null) {
      const dx = home.x - (end.left - (page.left + page.width / 2));
      const dy = home.y - (end.top - (page.top + page.height / 2));
      const moving = layer !== null ? [layer] : [splash, status];
      for (const element of moving) {
        const from = getComputedStyle(element).transform;
        if (!restingTransforms.has(element)) restingTransforms.set(element, from);
        const rest = restingTransforms.get(element);
        const to = Math.hypot(dx, dy) < 0.5 ? rest : `translate(${dx}px, ${dy}px) ${rest === "none" ? "" : rest}`;
        if (from === to) continue;
        glide.push([element, element.animate(
          [{ transform: from }, { transform: to }],
          { duration: 600, easing: outExpo, fill: "forwards" },
        )]);
      }
      await Promise.allSettled(glide.map(([, animation]) => animation.finished));
    }
    if (turn !== handoff) return;
    fade = loading.animate([{ opacity: getComputedStyle(loading).opacity }, { opacity: 0 }],
      { duration: 1000, easing: outExpo, fill: "forwards" });
    fade.onfinish = () => {
      if (turn !== handoff) return;
      loading.style.display = "none";
      dropFlakes();
    };
  }

  // The app is shown under the page, which fades out over a second.
  function reveal() {
    if (leaving) return;
    leaving = true;
    loading.style.pointerEvents = "none";
    alignAndFade();
  }

  // Back to the splash as it was before the intro: the turning mark and the status line.
  function toSplash() {
    animations.forEach((animation) => animation.cancel());
    if (layer !== null) layer.remove();
    layer = null;
    splash.style.visibility = "";
    status.style.visibility = "";
    // The splash stays where the logo landed, its status line under it.
    if (ended) {
      const shift = `translate(${end.left - box.left}px, ${end.top - box.top}px)`;
      splash.style.transform = shift;
      status.style.transform = shift;
    }
    turnMark();  // from the angle the intro's mark ended at
  }

  const box = splash.getBoundingClientRect();
  const page = loading.getBoundingClientRect();
  const scale = data ? box.width / data.width : 1;  // px per logo unit
  const markSize = data ? data.frame * scale : 0;
  const wanted =
    stored() && (!navigator.webdriver || asked === "1") && asked !== "0" &&
    !matchMedia("(prefers-reduced-motion: reduce)").matches && window.ediIntroWords !== undefined;

  window.ediIntro = {
    // The app has started: shown at once without the intro, else when the intro has ended.
    appLoaded(show) {
      loaded = true;
      show();
      // Without the intro, or after Disable, the splash just goes; after the intro it glides to Home and fades.
      if (!wanted || (layer === null && !ended)) {
        loading.style.display = "none";
        dropFlakes();
        return;
      }
      if (skip !== null) skip.disabled = false;
      if (ended) reveal();
    },
    // Home's wordmark, its offset from the window's centre and its mark's size (HomePage.qml, app_info.cpp).
    homeWordmark(x, y, mark) {
      if (!wanted || !Number.isFinite(x) || !Number.isFinite(y) || !(mark > 0)) return;
      const k = markSize / mark;
      const next = { x: x * k, y: y * k };
      const moved = home?.x !== next.x || home?.y !== next.y;
      home = next;
      if (homeHeard !== null) homeHeard();
      else if (moved && leaving && loading.style.display !== "none") alignAndFade();
    },
    // The page shows a message instead of the app: no intro over it.
    abort() {
      handoff++;
      stopHandoff();
      leaving = false;
      loading.style.opacity = "";
      loading.style.pointerEvents = "";
      if (layer !== null) toSplash();
      dropFlakes();
    },
    // The splash is shown again after a message.
    turnMark,
    // Settles once the intro's animations are running and a frame has been drawn (at once without the intro), so
    // the app's start, which keeps the page busy, cannot hold them on their first frame.
    ready: Promise.resolve(),
  };
  if (!wanted) {
    turnMark();
    return;
  }

  // Where the logo lands: Home's wordmark, as the app last laid it out in this browser (HomePage.qml keeps its offset
  // from the window's centre), scaled to this size of mark, so the page fades out over the same logo as on the
  // desktop. Before the app has run here once, the splash's own place, and the logo glides to Home once the app says
  // where it is (alignAndFade).
  const end = (() => {
    try {
      const kept = JSON.parse(localStorage.getItem("edi.homeWordmark"));
      if (Number.isFinite(kept?.x) && Number.isFinite(kept?.y) && kept.mark > 0) {
        const k = markSize / kept.mark;
        return { left: page.left + page.width / 2 + kept.x * k, top: page.top + page.height / 2 + kept.y * k };
      }
    } catch (e) {
      // no storage or nothing kept: the splash's place
    }
    return { left: box.left, top: box.top };
  })();
  layer = document.createElement("div");
  layer.className = "intro";
  loading.appendChild(layer);
  loading.classList.add("introducing");
  splash.style.visibility = "hidden";
  status.style.visibility = "hidden";

  // The splash stays centred as the viewport changes. Keep the intro on the same origin.
  function position(element, x, y) {
    element.style.left = `calc(50% + ${x - (page.left + page.width / 2)}px)`;
    element.style.top = `calc(50% + ${y - (page.top + page.height / 2)}px)`;
  }

  // A word as an outline.
  function word(key) {
    const shape = data.words[key];
    const height = data.ascent + data.descent;
    const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    svg.setAttribute("viewBox", `0 ${-data.ascent} ${shape.advance} ${height}`);
    svg.setAttribute("width", shape.advance * scale);
    svg.setAttribute("height", height * scale);
    svg.style.opacity = "0";
    svg.dataset.word = key;
    const path = document.createElementNS("http://www.w3.org/2000/svg", "path");
    path.setAttribute("d", shape.d);
    svg.appendChild(path);
    layer.appendChild(svg);
    return svg;
  }
  // One call for each property of an element: see the top of the file.
  function play(element, keyframes, start, duration, easing = "linear") {
    const animation = element.animate(keyframes, { delay: start, duration, easing, fill: "both" });
    animations.push(animation);
    return animation;
  }

  // The atlas lets the compositor change the cloth shape while Wasm starts on the main thread.
  function seasonalHat(seasonal, frames, markSize, start) {
    const tileWidth = 112;
    const tileHeight = 64;
    const originX = 82 - seasonal.hatDiameter / 2;
    const originY = 32;
    const columns = 8;
    const rows = Math.ceil(frames.length / columns);
    const unit = markSize / seasonal.hatDiameter;
    const viewport = document.createElement("div");
    viewport.style.position = "absolute";
    viewport.style.overflow = "hidden";
    viewport.style.pointerEvents = "none";
    position(viewport, end.left - originX * unit, end.top - originY * unit);
    viewport.style.width = `${tileWidth * unit}px`;
    viewport.style.height = `${tileHeight * unit}px`;
    viewport.setAttribute("aria-hidden", "true");
    const atlas = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    atlas.setAttribute("viewBox", `0 0 ${tileWidth * columns} ${tileHeight * rows}`);
    atlas.setAttribute("width", tileWidth * unit * columns);
    atlas.setAttribute("height", tileHeight * unit * rows);
    atlas.innerHTML = `${decemberHatSvg.defs(seasonal, "intro-hat")}
      ${frames.map(({ elapsed }, index) => {
        const pose = seasonal.hatPose(elapsed);
        const x = index % columns * tileWidth + originX + pose.x;
        const y = Math.floor(index / columns) * tileHeight + originY + pose.y;
        return `<g transform="translate(${x} ${y}) rotate(${pose.tilt})">${decemberHatSvg.cloth(pose, "intro-hat")}</g>`;
      }).join("")}`;
    viewport.appendChild(atlas);
    layer.appendChild(viewport);
    play(viewport, frames.map(({ offset, pose }) => ({
      offset, transform: `translate(${pose.x}px, ${pose.top}px)`,
    })), start, seasonal.duration);
    play(atlas, frames.map(({ offset }, index) => ({
      offset, easing: "steps(1, end)",
      transform: `translate(${-index % columns * tileWidth * unit}px, ${-Math.floor(index / columns) * tileHeight * unit}px)`,
    })), start, seasonal.duration);
  }

  // The snow lies where the logo lands, behind the words and the mark and in front of them. Every moment is drawn
  // before the intro starts, so the compositor only moves from tile to tile.
  function snowBank(seasonal, frames, markSize, start) {
    const unit = markSize / 100;
    const distance = seasonal.rollDistance(end.left, markSize) / markSize;
    const moments = [];
    const tileAt = frames.map(({ elapsed, pose }) => {
      const time = snow.recordedTime(elapsed, distance);
      const last = moments.at(-1);
      // Once the flakes are down the snow only settles by a hair, so a few moments show it.
      const pause = time > snow.lastMove && time < snow.atRest ? 0.1 : 0;
      if (!last || time > Math.max(snow.firstMove, last.time + pause)) moments.push({ time, markShift: pose.x / unit });
      return moments.length - 1;
    });
    for (const front of [false, true]) {
      const tiles = snowTiles(moments, front, unit);
      const viewport = document.createElement("div");
      viewport.style.cssText = `position: absolute; overflow: hidden; pointer-events: none;
        width: ${tiles.width}px; height: ${tiles.height}px`;
      viewport.setAttribute("aria-hidden", "true");
      position(viewport, end.left + snow.bounds.left * unit, end.top + snow.bounds.top * unit);
      viewport.append(tiles.canvas);
      if (front) layer.append(viewport);
      else layer.prepend(viewport);
      play(viewport, [{ opacity: 0 }, { opacity: 1 }], start + 250, 250);
      play(tiles.canvas, frames.map(({ offset }, index) => ({
        offset, easing: "steps(1, end)",
        transform: `translate(${-(tileAt[index] % tiles.columns) * tiles.stepX}px,
          ${-Math.floor(tileAt[index] / tiles.columns) * tiles.stepY}px)`,
      })), start, seasonal.duration);
    }
  }

  // The tagline, centred on the page, "easy" laid out in SemiBold: one line, or two where it does not fit with its
  // margins (ADR-0117), the same size of letters in both.
  const w = data.words;
  const firstWidth = (w.making.advance + w.diffraction.advance) * scale;
  const secondWidth = (w.middle.advance + w.easyBold.advance) * scale;
  const [making, diffraction, middle, easyBold, easy] = ["making", "diffraction", "middle", "easyBold", "easy"].map(word);
  const breaks = () => firstWidth + secondWidth + 2 * 16 > loading.clientWidth;
  let twoLines = breaks();
  // Puts the words in their places and returns their ways to the logo.
  function layWords() {
    const space = twoLines ? data.space * scale : 0;  // before "data", nothing at a line's start
    const halfStep = twoLines ? 0.275 * markSize : 0;
    const centred = (width) => page.left + (page.width - width) / 2;
    const middleY = page.top + page.height / 2;
    const makingX = centred(twoLines ? firstWidth : firstWidth + secondWidth);
    const diffractionX = makingX + w.making.advance * scale;
    const middleX = twoLines ? centred(secondWidth - space) - space : makingX + firstWidth;
    const easyX = middleX + w.middle.advance * scale;
    const ways = [];
    for (const [element, x, y, baseline] of [
      [making, makingX, -halfStep], [middle, middleX, halfStep],
      [diffraction, diffractionX, -halfStep, data.baselines.diffraction],
      [easyBold, easyX, halfStep, data.baselines.easy], [easy, easyX, halfStep, data.baselines.easy],
    ]) {
      position(element, x, middleY + y - data.ascent * scale);
      if (baseline === undefined) continue;
      const wayX = end.left + data.nameX * scale - x;
      const wayY = end.top + baseline * scale - middleY - y;
      ways.push([element, [{ transform: "translate(0, 0)" }, { transform: `translate(${wayX}px, ${wayY}px)` }]]);
    }
    return ways;
  }

  // The timing of HomeIntro.qml: a 1 s pause, a 1.5 s fade-in, a 2.5 s hold, a 2 s fade of the other
  // words, then the 1 s move with the mark's 1.2 s roll starting with it.
  // An opacity through [time, value] points, in ms after the page's start.
  const fadeThrough = (element, points) => {
    const start = points[0][0];
    const duration = points[points.length - 1][0] - start;
    play(element, points.map(([time, opacity]) => ({ offset: (time - start) / duration, opacity })), start, duration);
  };
  const fadeIn = [[1000, 0], [2500, 1]];
  fadeThrough(diffraction, fadeIn);
  for (const element of [making, middle]) fadeThrough(element, [...fadeIn, [5000, 1], [7000, 0]]);
  const moves = layWords().map(([element, way]) => play(element, way, 7000, 1000, outExpo));
  // A phone turned during the intro.
  window.addEventListener("resize", () => {
    if (layer === null || breaks() === twoLines) return;
    twoLines = !twoLines;
    layWords().forEach(([, way], i) => moves[i].effect.setKeyframes(way));
  });
  // "easy" turns Regular over the middle of the move, as on the desktop: from 0.2 to 0.8 of the move's out-expo
  // progress, which it reaches 32 ms and 232 ms after the move starts.
  const lightAt = (t) => Math.min(1, Math.max(0, (1 - Math.pow(2, -10 * t) - 0.2) / 0.6));
  const light = [];
  for (let i = 0; i <= 20; ++i) light.push([7032 + 10 * i, i % 20 === 0 ? i / 20 : lightAt(0.0322 + (0.2322 - 0.0322) * i / 20)]);
  fadeThrough(easyBold, [...fadeIn, ...light.map(([time, value]) => [time, 1 - value])]);
  fadeThrough(easy, light);

  // The mark rolls without slipping, quartic ease-out: its turn is the distance over its radius. Before the roll it
  // waits beyond the left edge, where the roll's first frame holds it.
  const mark = document.createElement("div");
  mark.className = "intro-mark";
  mark.style.width = `${markSize}px`;
  mark.style.height = `${markSize}px`;
  position(mark, end.left, end.top);
  const markImage = document.createElement("img");
  markImage.src = splash.querySelector(".mark").src;
  markImage.alt = "";
  mark.appendChild(markImage);
  layer.appendChild(mark);
  const seasonalEffects = {
    "snowy-cuff-long": haveHat ? { motion: decemberIntro, overlay: seasonalHat } : null,
    "snow-bank": snow ? { motion: { ...decemberIntro, duration: snow.duration }, overlay: snowBank } : null,
  };
  const effect = season && seasonalEffects[season.intro];
  const seasonal = effect && effect.motion;
  const rollDuration = seasonal ? seasonal.duration : 1200;
  const roll = [];
  if (seasonal) {
    const distance = seasonal.rollDistance(end.left, markSize);
    const gap = (data.nameX - data.frame) * scale;
    const count = Math.ceil(rollDuration / 1000 * 36);
    const frames = Array.from({ length: count + 1 }, (_, index) => {
      const offset = index / count;
      const elapsed = offset * rollDuration;
      return { offset, elapsed, pose: seasonal.wheelPose(elapsed, markSize, distance, gap) };
    });
    for (const { offset, pose } of frames) {
      roll.push({
        offset,
        transform: `translate(${pose.x}px, ${pose.y}px) scale(${pose.scaleX}, ${pose.scaleY}) rotate(${pose.turn}deg)`,
      });
    }
    effect.overlay(seasonal, frames, markSize, 7000);
  } else {
    const distance = end.left + markSize * 1.2;
    for (let i = 0; i <= 60; ++i) {
      const left = Math.pow(1 - i / 60, 4) * distance;
      roll.push({ offset: i / 60, transform: `translate(${-left}px, 0) rotate(${(-left / (markSize / 2)) * (180 / Math.PI)}deg)` });
    }
  }
  // The intro ends when the roll has finished on the animations' own clock, which starts with the first frame drawn
  // and so can lag a timer started now.
  play(mark, roll, 7000, rollDuration).finished.then(() => {
    ended = true;
    if (loaded) reveal();
    else toSplash();
  }, () => {});

  // Skip (once the app is ready) and Disable, text buttons at the bottom. Their gap to the page's edge
  // equals the space between them.
  const buttons = document.createElement("div");
  buttons.className = "intro-buttons";
  skip = document.createElement("button");
  skip.textContent = "Skip";
  skip.disabled = !loaded;
  skip.onclick = () => reveal();
  const disable = document.createElement("button");
  disable.textContent = "Disable";
  disable.onclick = () => {
    store(false);
    if (loaded) reveal();
    else toSplash();
  };
  buttons.append(skip, disable);
  layer.appendChild(buttons);

  const frame = () => new Promise((resolve) => requestAnimationFrame(() => requestAnimationFrame(resolve)));
  window.ediIntro.ready = Promise.all(animations.map((animation) => animation.ready)).then(frame, frame);
})();
