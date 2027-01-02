// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import "../../../app/qml/Components/JanuarySnow.js" as Snow
import "../../../app/qml/Components/JanuarySnowFrames.js" as SnowFrames

// The intro's sentence stands in one line, or in two where it does not fit with its margins; the few flakes a turning
// logo throws up fall back at once, clear of the name and of the snow's straight lower edge (ADR-0117).
TestCase {
    id: testCase
    name: "HomeIntroLines"
    when: windowShown
    width: 1280
    height: 800

    readonly property string components: "qrc:/qt/qml/edi/app/qml/Components/"

    function made(name, properties) {
        const component = Qt.createComponent(components + name);
        verify(component.status === Component.Ready, component.errorString());
        return createTemporaryObject(component, testCase, properties);
    }

    function test_the_sentence_fits_data() {
        return [
            {tag: "320", width: 320, lines: 2},
            {tag: "360", width: 360, lines: 2},
            {tag: "390", width: 390, lines: 2},
            {tag: "1280", width: 1280, lines: 1}
        ];
    }
    function test_the_sentence_fits(row) {
        const wordmark = made("Wordmark.qml", {markDiameter: 70});
        const intro = made("HomeIntro.qml", {wordmark: wordmark, width: row.width, height: 700, wordsIn: 1});
        const words = Array.from(intro.children).filter(item => item.text !== undefined && item.opacity > 0);
        compare(words.map(word => word.text.trim()).join(" "), "Making diffraction data analysis easy");
        const baselines = words.map(word => Math.round(word.y + word.baselineOffset));
        compare(new Set(baselines).size, row.lines, "The sentence stands in its number of lines");
        compare(new Set(words.map(word => word.font.pixelSize)).size, 1, "All letters have one size");
        // The ink: a space at either end of a word is not part of it.
        const space = text => intro.regularFace.advanceWidth(text);
        for (const line of new Set(baselines)) {
            const here = words.filter((word, i) => baselines[i] === line);
            const last = here[here.length - 1];
            const left = here[0].x + (here[0].text.startsWith(" ") ? space(" ") : 0);
            const right = last.x + last.implicitWidth;
            verify(left >= 16 && right <= row.width - 16, `The line keeps its margins: ${left} to ${right} of ${row.width}`);
            fuzzyCompare(left, row.width - right, 2, "The line is centred");
        }
    }

    // The share of the turn done: Qt's OutElastic for Home's spin and OutInElastic for the loading logo, both with
    // amplitude 1 and period 0.3 (qeasingcurve.cpp). Each half of the second rises by 0.5 only, and so its swings come
    // earlier.
    function turned(share, loading) {
        const height = loading ? 0.5 : 1;
        const wave = u => Math.pow(2, -10 * Math.abs(u)) * Math.sin((u - 0.3 / (2 * Math.PI) * Math.asin(height)) * 2 * Math.PI / 0.3);
        if (!loading)
            return wave(share) + 1;
        return share < 0.5 ? wave(2 * share) + 0.5 : 0.5 - wave(2 * share - 2);
    }

    function test_flakes_of_a_turn_data() {
        return [{tag: "Home's spin", duration: 2500, loading: false}, {tag: "loading logo", duration: 2000, loading: true}];
    }
    function test_flakes_of_a_turn(row) {
        const flakes = Snow.januarySnow(SnowFrames.januarySnowFrames).turnFlakes(row.duration, row.loading);
        verify(flakes.length > 0 && flakes.length <= 12, "A few flakes");
        for (const flake of flakes) {
            verify(flake.start >= 0 && flake.start < row.duration && flake.life < 800, "It falls back at once");
            for (let age = 0; age <= flake.life; age += flake.life / 20) {
                const at = flake.place(age);
                verify(at.x + flake.size < 105, "It stays clear of the name");
                verify(at.y + flake.size < 103, "It stays above the snow's lower edge");
            }
        }
        const fast = flakes.filter(flake => Math.min(flake.start, row.loading ? row.duration - flake.start : flake.start) < row.duration * 0.15);
        verify(fast.length > flakes.length / 2, "Most rise where the turn is fastest");
        for (const flake of flakes) {
            const clockwise = (row.loading ? 1 : -1) * (turned(flake.start / row.duration + 0.001, row.loading) - turned(flake.start / row.duration, row.loading));
            const along = flake.place(flake.life).x - flake.place(0).x;
            verify(Math.abs(along) > 10 && (along < 0) === (clockwise > 0), `It goes the way the foot runs: ${flake.start}`);
        }
    }

    // Home draws them while its logo turns, and only then.
    function test_home_draws_the_flakes() {
        failOnWarning(/qml|QML|\.js:/);
        const bank = made("JanuarySnowLayer.qml", {
            diameter: 100,
            snow: Snow.januarySnow(SnowFrames.januarySnowFrames),
            front: true,
            turnDuration: 2500,
            x: 50,
            y: 50
        });
        bank.parent = testCase.Window.window.contentItem;  // a TestCase is invisible, and so is all in it
        const flying = () => Array.from(bank.children).filter(item => item.age !== undefined && item.visible);
        compare(flying().length, 0, "None while the logo rests");
        bank.turnElapsed = 300;
        verify(flying().length >= 3, "A few are in the air early in the turn");
        for (const flake of flying()) {
            verify(flake.width > 2 && flake.color.a > 0.5, "The flake can be seen");
            verify(flake.x > 0 && flake.x + flake.width < 105 && flake.y > 50 && flake.y + flake.height < 103, `It is at the mark's foot: ${flake.x}, ${flake.y}`);
        }
        bank.turnElapsed = 2000;
        compare(flying().length, 0, "All are back before the turn ends");
    }
}
