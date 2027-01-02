// SPDX-License-Identifier: BSD-3-Clause
// The seasons Home decorates itself for (ADR-0117).
var homeSeasons = (() => {
    // Annual ranges use inclusive month/day values such as 1201 for December 1.
    const seasons = [
        { from: 1201, through: 1231, intro: "snowy-cuff-long", ambience: "high-flakes", idle: "cuff-flex" },
        { from: 101, through: 131, intro: "snow-bank", ambience: "high-flakes", idle: "snow-bank" },
    ];

    function forDay(day) {
        if (day <= 0) return null;
        return seasons.find(({ from, through }) => from <= through
            ? day >= from && day <= through
            : day >= from || day <= through) || null;
    }

    function browserDay(now) {
        const parts = new Intl.DateTimeFormat("en", {
            timeZone: "Europe/Copenhagen",
            month: "numeric",
            day: "numeric",
        }).formatToParts(now);
        const month = parts.find(part => part.type === "month");
        const day = parts.find(part => part.type === "day");
        return Number(month.value) * 100 + Number(day.value);
    }

    return { forDay: forDay, browserDay: browserDay };
})();
