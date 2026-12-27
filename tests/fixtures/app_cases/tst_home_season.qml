// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import "../../../app/qml/Components/HomeSeasons.js" as Holidays

// The hat and the snow stay from 1 December through 10 January, over New Year (ADR-0117). The app, the browser app and
// the website read this one file.
TestCase {
    name: "HomeSeason"

    function test_the_days_data() {
        return [
            {tag: "30 November", day: new Date(2026, 10, 30, 12), shown: false},
            {tag: "1 December", day: new Date(2026, 11, 1, 12), shown: true},
            {tag: "31 December", day: new Date(2026, 11, 31, 12), shown: true},
            {tag: "1 January", day: new Date(2027, 0, 1, 12), shown: true},
            {tag: "10 January", day: new Date(2027, 0, 10, 12), shown: true},
            {tag: "11 January", day: new Date(2027, 0, 11, 12), shown: false}
        ];
    }
    function test_the_days(row) {
        const season = Holidays.homeSeasons.forDay((row.day.getMonth() + 1) * 100 + row.day.getDate());
        compare(season !== null, row.shown);
        if (row.shown) {
            compare(season.intro, "snowy-cuff-long");
            compare(season.ambience, "high-flakes");
            compare(season.idle, "cuff-flex");
        }
    }
}
