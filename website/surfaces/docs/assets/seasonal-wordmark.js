// SPDX-License-Identifier: BSD-3-Clause
(() => {
  "use strict";
  if (typeof homeSeasons === "undefined" || typeof decemberIntro === "undefined" ||
      typeof decemberHatSvg === "undefined") return;

  let nextCheck;

  function update() {
    clearTimeout(nextCheck);
    const showHat = homeSeasons.forDay(homeSeasons.browserDay())?.idle === "cuff-flex";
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
    nextCheck = setTimeout(update, 60000 - Date.now() % 60000);
  }

  document.addEventListener("visibilitychange", () => { if (!document.hidden) update(); });
  update();
})();
