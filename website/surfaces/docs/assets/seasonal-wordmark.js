// SPDX-License-Identifier: BSD-3-Clause
// The website's seasonal decorations (ADR-0117). Loaded in the page head: the logo partial calls update() right after
// each wordmark, so a page never shows the plain logo before the hat.
var edSeasonalWordmark = (() => {
  "use strict";
  if (typeof homeSeasons === "undefined" || typeof decemberIntro === "undefined" ||
      typeof decemberHatSvg === "undefined") return null;

  let nextCheck;

  function season() {
    return homeSeasons.forDay(homeSeasons.browserDay());
  }

  function update() {
    clearTimeout(nextCheck);
    const showHat = season()?.idle === "cuff-flex";
    document.querySelectorAll(".ed-wordmark").forEach((logo, index) => {
      const current = logo.querySelector("[data-resting-hat]");
      if (!showHat) {
        current?.remove();
        logo.classList.remove("ed-wordmark--seasonal");
        return;
      }
      const circle = logo.querySelector("[data-wordmark-circle]");
      if (current || !circle) return;
      const radius = circle.r.baseVal.value + parseFloat(getComputedStyle(circle).strokeWidth) / 2;
      const left = circle.cx.baseVal.value - radius;
      const top = circle.cy.baseVal.value - radius;
      circle.parentElement.insertAdjacentHTML("beforeend", decemberHatSvg.resting(
        decemberIntro, `site-hat-${index}`, left, top, radius * 2,
      ));
      logo.classList.add("ed-wordmark--seasonal");
    });
    snow.update(season()?.ambience === "high-flakes");
    nextCheck = setTimeout(update, 60000 - Date.now() % 60000);
  }

  // The app's High Flakes in the header band above the page's full-width rule, on every page but the home page,
  // whose own animation fills it. A canvas laid over the band takes no space and no clicks, and draws at the app's
  // 24 frames a second only while the page is shown and motion is allowed.
  const snow = (() => {
    const reducedMotion = matchMedia("(prefers-reduced-motion: reduce)");
    let canvas = null;
    let flakes = [];
    let frame = 0;
    let last = 0;
    let elapsed = 0;
    let wanted = false;

    function fade(start, end, value) {
      const t = Math.max(0, Math.min(1, (value - start) / (end - start)));
      return t * t * (3 - 2 * t);
    }

    function makeFlakes(width) {
      const count = Math.max(10, Math.min(40, Math.round(width / 48)));
      return Array.from({ length: count }, (_, index) => ({
        lane: (index + Math.random()) / count,
        phase: Math.random(),
        speed: 18 + Math.random() * 8,  // pixels a second, as the app's flakes fall on Home
        radius: 2.25 * (0.56 + Math.random() * 0.5),
        strength: 0.4 * (0.6 + Math.random() * 0.4),
        angle: Math.random() * Math.PI,
      }));
    }

    function resize() {
      const band = canvas.parentElement;
      const ratio = window.devicePixelRatio || 1;
      canvas.width = Math.round(band.clientWidth * ratio);
      canvas.height = Math.round(band.clientHeight * ratio);
      if (flakes.length === 0 || Math.abs(flakes.length - makeFlakes(band.clientWidth).length) > 2)
        flakes = makeFlakes(band.clientWidth);
    }

    function draw(now) {
      frame = requestAnimationFrame(draw);
      if (now - last < 40) return;
      elapsed += last ? Math.min(now - last, 100) / 1000 : 0;
      last = now;
      const ratio = window.devicePixelRatio || 1;
      const width = canvas.width / ratio;
      const height = canvas.height / ratio;
      const context = canvas.getContext("2d");
      context.setTransform(ratio, 0, 0, ratio, 0, 0);
      context.clearRect(0, 0, width, height);
      context.strokeStyle = document.body.getAttribute("data-md-color-scheme") === "slate" ? "#d6eaf5" : "#60879d";
      context.lineCap = "round";
      for (const flake of flakes) {
        const progress = (flake.phase + elapsed * flake.speed / (height + 8)) % 1;
        const opacity = flake.strength * fade(0, 0.13, progress) * (1 - fade(0.7, 1, progress));
        if (opacity < 0.01) continue;
        const x = width * (flake.lane + 0.009 * Math.sin(progress * Math.PI * 2 + flake.angle));
        const y = -4 + (height + 8) * progress;
        const turn = flake.angle + progress * 0.66;
        context.globalAlpha = opacity;
        context.lineWidth = 0.72;
        context.beginPath();
        for (let arm = 0; arm < 3; ++arm) {
          const dx = Math.cos(turn + arm * Math.PI / 3) * flake.radius;
          const dy = Math.sin(turn + arm * Math.PI / 3) * flake.radius;
          context.moveTo(x - dx, y - dy);
          context.lineTo(x + dx, y + dy);
        }
        context.stroke();
      }
    }

    function apply() {
      const band = document.querySelector(".md-header");
      const run = wanted && !reducedMotion.matches && band !== null && !document.querySelector("[data-network-hero]");
      if (!run) {
        cancelAnimationFrame(frame);
        canvas?.remove();
        canvas = null;
        return;
      }
      if (canvas) return;
      canvas = document.createElement("canvas");
      canvas.className = "ed-header-snow";
      canvas.setAttribute("aria-hidden", "true");
      band.append(canvas);
      new ResizeObserver(() => { if (canvas) resize(); }).observe(band);
      resize();
      last = 0;
      frame = requestAnimationFrame(draw);
    }

    reducedMotion.addEventListener("change", apply);
    return {
      update(on) {
        wanted = on;
        if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", apply, { once: true });
        else apply();
      },
    };
  })();

  document.addEventListener("visibilitychange", () => { if (!document.hidden) update(); });
  document.addEventListener("DOMContentLoaded", update);
  return { update };
})();
