// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import "../../../app/qml/Components/HomeSeasons.js" as Holidays

// The hat is there from 1 to 31 December and the snow around the logo from 1 to 31 January, every year (ADR-0117). The
// app, the browser app and the website read this one file.
TestCase {
    name: "HomeSeason"

    function test_the_days_data() {
        return [
            {tag: "30 November", day: new Date(2026, 10, 30, 12), intro: "", idle: ""},
            {tag: "1 December", day: new Date(2026, 11, 1, 12), intro: "snowy-cuff-long", idle: "cuff-flex"},
            {tag: "31 December", day: new Date(2026, 11, 31, 12), intro: "snowy-cuff-long", idle: "cuff-flex"},
            {tag: "1 January", day: new Date(2027, 0, 1, 12), intro: "snow-bank", idle: "snow-bank"},
            {tag: "31 January", day: new Date(2027, 0, 31, 12), intro: "snow-bank", idle: "snow-bank"},
            {tag: "1 February", day: new Date(2027, 1, 1, 12), intro: "", idle: ""},
            {tag: "1 January of another year", day: new Date(2031, 0, 1, 12), intro: "snow-bank", idle: "snow-bank"}
        ];
    }
    function test_the_days(row) {
        const season = Holidays.homeSeasons.forDay((row.day.getMonth() + 1) * 100 + row.day.getDate());
        compare(season !== null, row.intro !== "", "Home is decorated on the days of a season only");
        if (season !== null) {
            compare(season.intro, row.intro, "The intro is the season's own");
            compare(season.ambience, "high-flakes", "The same flakes fall in both seasons");
            compare(season.idle, row.idle, "Home keeps the season's own decoration");
        }
    }
}
