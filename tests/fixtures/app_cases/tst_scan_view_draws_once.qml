// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app
import edi.app.test

// A scan view shown again over other x limits, with every pattern it shows read before: the limits come with its
// patterns, so the lines it had are kept, and drawn once.
TestCase {
    id: test

    name: "ScanViewDrawsOnce"
    when: windowShown

    property var window: null
    readonly property var project: Session.project

    function init() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        window.width = 1440;
        window.height = 900;
        window.visible = true;
    }
    function cleanup() {
        Session.closeProject();
        window.destroy();
        window = null;
    }

    // The one on the page shown: the others stand beside the window.
    function find(item, accepts) {
        if (!item.visible)
            return null;
        if (accepts(item)) {
            const x = item.mapToItem(null, item.width / 2, 0).x;
            return x > 0 && x < window.width ? item : null;
        }
        for (const child of item.children) {
            const found = find(child, accepts);
            if (found)
                return found;
        }
        return null;
    }
    function named(name) {
        return find(window.contentItem, item => item.objectName === name);
    }
    function drawing(mode) {
        return find(window.contentItem, item => item.traceBuildCount !== undefined && item.mode === mode && item.active);
    }
    function show(tab) {
        tryVerify(() => named("mainArea.tab." + tab) !== null, 20000);
        // Not taken while the page is still opening.
        tryVerify(() => {
            if (drawing(tab) === null)
                mouseClick(named("mainArea.tab." + tab));
            wait(100);
            return drawing(tab) !== null;
        }, 20000);
    }
    function quiet(mode) {
        tryVerify(() => drawing(mode) !== null, 20000);
        tryVerify(() => project.scanViews.pending === 0, 20000);
        let draws = -1;
        tryVerify(() => {
            const same = draws === drawing(mode).redrawCount;
            draws = drawing(mode).redrawCount;
            if (!same)
                wait(400);
            return same && draws > 0;
        }, 20000);
    }

    // The plot's pixels, without what hovers under the pointer.
    function picture() {
        mouseMove(window.contentItem, 2, window.height - 2);
        wait(500);
        const plot = drawing("stacked");
        const image = grabImage(window.contentItem);
        const start = plot.mapToItem(window.contentItem, 0, 0);
        const pixels = [];
        for (let y = Math.ceil(start.y); y < start.y + plot.height - 1; y += 2) {
            for (let x = Math.ceil(start.x); x < start.x + plot.width - 1; x += 2)
                pixels.push(String(image.pixel(x, y)));
        }
        return pixels;
    }

    function test_cached_rows_over_other_limits() {
        const copy = TestFiles.copyFolder(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_cosio-d20_scan-213f/project"));
        const analysis = TestFiles.readText(copy + "/analysis/analysis.edi");
        verify(TestFiles.writeText(copy + "/analysis/analysis.edi", analysis.replace("file_pattern *.dat", "file_pattern 01_21?_*.dat")));
        // Three of the four end earlier.
        for (const file of ["01_211_002p3630", "01_212_002p3560", "01_213_002p3440"]) {
            const path = `${copy}/experiments/d20_scan/${file}.dat`;
            const lines = TestFiles.readText(path).split("\n");
            verify(TestFiles.writeText(path, lines.slice(0, 1000).join("\n") + "\n"));
        }
        verify(Session.openProject(TestFiles.url(copy)), Session.lastError);
        AppState.open(AppState.Page.Analysis);
        tryVerify(() => !project.calculating, 30000);

        show("stacked");
        quiet("stacked");
        const wide = drawing("stacked").xMax;
        const first = picture();
        show("map");
        quiet("map");
        compare(drawing("map").xMax, wide);
        // The Map over the three rows of the shorter patterns.
        const chart = named("scanView.map");
        const low = project.scanViews.rowMin;
        const high = project.scanViews.rowMax;
        for (const rows of [[low, low + (high - low) * 0.7], [high - (high - low) * 0.7, high]]) {
            chart.zoomY = rows;
            wait(1000);
            quiet("map");
            if (drawing("map").xMax < wide)
                break;
        }
        const narrow = drawing("map").xMax;
        verify(narrow < wide - 10, `${narrow} of ${wide}`);

        for (const [mode, limit] of [["stacked", wide], ["map", narrow], ["stacked", wide]]) {
            const hidden = {};
            const all = item => {
                if (item.traceBuildCount !== undefined && item.mode === mode)
                    hidden[item] = [item, item.traceBuildCount, item.redrawCount];
                for (const child of item.children)
                    all(child);
            };
            all(window.contentItem);
            show(mode);
            wait(300);
            quiet(mode);
            const [shown, builds, draws] = hidden[drawing(mode)];
            compare(shown.xMax, limit, mode);
            compare(shown.traceBuildCount - builds, 0, `${mode}: no line worked out again`);
            compare(shown.redrawCount - draws, 1, `${mode}: drawn once`);
        }
        const again = picture();
        verify(new Set(again).size > 10, "lines are drawn");
        compare(again.length, first.length);
        compare(again.filter((pixel, index) => pixel !== first[index]).length, 0, "the same picture as at first");
    }
}
