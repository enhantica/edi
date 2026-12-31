// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import ChartBackendAcceptance 1.0
import "../../unit/app/RenderedTable.js" as Render
import "../../unit/app/UiInteraction.js" as Ui
import "../../unit/app/ApprovedPalette.js" as Approved
import "../../fixtures/scan_views/input.js" as Input

Item {
    Component {
        id: factory
        Main {
            visible: true
            width: 1400
            height: 900
        }
    }
    TestCase {
        id: test
        name: "HiddenScanRedraws"
        when: windowShown
        property var app: null
        property var charts: []
        property url projectRoot
        function cleanup() {
            if (app) {
                app.close();
                app.destroy();
            }
            app = null;
            charts = [];
            Session.closeProject();
            Preferences.resetToDefaults();
        }
        function frame() {
            app.update();
            verify(waitForPolish(app.contentItem) && waitForRendering(app.contentItem), "Hidden-work observations follow actual completed application frames");
        }
        function settle() {
            tryVerify(() => !Ui.moving(app.contentItem), 3000, "Page and tab transitions finish before hidden-work counters are observed");
            frame();
        }
        function page(name) {
            return Render.descendants(app.contentItem).find(item => item.pageName === name);
        }
        function show(pageName, mode) {
            Ui.click(test, Probe, app, "appBar.tab." + pageName);
            settle();
            let tab;
            tryVerify(() => {
                const owner = page(pageName);
                tab = owner && owner.pageViewItem
                    ? Array.from(owner.pageViewItem.tabs)
                        .find(item => item.objectName === "mainArea.tab." + mode)
                    : null;
                return tab && tab.visible && tab.enabled;
            }, 5000, "The measured joint project offers the requested scan-view tab");
            Ui.click(test, Probe, app, tab.objectName);
            settle();
            const result = Render.descendants(page(pageName)).find(item => item.objectName === "scanView." + mode && item.shown && item.visible);
            verify(result !== undefined, "The redraw gate reaches the actual shown page-owned scan chart");
            tryCompare(result.scan, "loaded", 2, 8000, "Both independently authored datasets populate every scan view");
            frame();
            return result;
        }
        function traceLayer(chart) {
            const result = findChild(chart, "scanView." + chart.mode + ".layer");
            verify(result !== null && typeof result.traceBuildCount === "number", "Every page-owned scan layer exposes its actual reduced-dataset build count");
            return result;
        }
        function dataText(shape) {
            const knots = shape === "left" ? [[10, 0], [20, 255], [30, 255], [40, 0], [65, 0], [80, 0]] : shape === "middle" ? [[10, 0], [25, 0], [35, 255], [45, 255], [55, 0], [80, 0]] : [[10, 0], [25, 0], [40, 0], [55, 255], [65, 255], [80, 0]];
            return knots.map(point => point[0] + " " + (point[1] === 0 ? 245 : 0));
        }
        function backgroundBlock(shape) {
            return "_background.type line-segment\nloop_\n_background.id\n_background.position\n_background.intensity\n"
                + dataText(shape).map((row, index) => (index + 1) + " " + row).join("\n") + "\n\n";
        }
        function prepareObservations() {
            const columns = "loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n";
            for (const name of ["expt_n2", "expt_s2"]) {
                const file = "experiments/" + name + ".edi";
                const source = SettingsProof.text(projectRoot, file);
                const start = source.indexOf(columns);
                verify(start >= 0, "The fixture has a writable measured column loop");
                const input = source.slice(0, start)
                    .replace(/^_background\.type[^\n]*\n/m, "")
                    .replace(/loop_\n_background\.id[\s\S]*?(?=\n\n|$)/, "");
                const rows = [10, 20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 80]
                    .map(axis => axis + " 255 1").join("\n");
                verify(SettingsProof.write(projectRoot, file, input + backgroundBlock("left") + columns + rows + "\n"),
                       "Author fixed measurements and a line-segment background before opening");
            }
        }
        function editBackgrounds(shape) {
            for (const item of Probe.rows(Session.project.experiments)) {
                const block = item.experiment.text;
                const text = block.inputText.replace(/^_background\.type[^\n]*\n/m, "")
                    .replace(/loop_\n_background\.id[\s\S]*?(?=\n\n|$)/, "");
                compare(Session.project.applyText(block.file, block.withOutputs(text + "\n" + backgroundBlock(shape))),
                        "", "An admitted background edit changes the plotted signal without a new measurement");
            }
        }
        function reload(shape) {
            editBackgrounds(shape);
            tryVerify(() => !Session.project.calculating, 15000,
                      "Background edits settle before the hidden view is exposed");
            compare(Session.project.currentExperiment.pattern.count, 12,
                    "Both plots retain the authored measured grid after background edits");
            frame();
        }
        function work() {
            return charts.map(chart => traceLayer(chart).traceBuildCount);
        }
        function assertHiddenUnchanged(before, target) {
            const wanted = charts.indexOf(target);
            const order = [wanted].concat(charts.map((chart, index) => index).filter(index => index !== wanted));
            for (const index of order) {
                verify(!charts[index].shown, "The hidden-work scenario leaves every warmed scan view unshown");
                compare(traceLayer(charts[index]).traceBuildCount, before[index], "A Stacked or Map view hidden by its page or tab performs no reduction or trace build on dataset changes");
            }
        }
        function sample(image, chart, xValue, yValue) {
            const drawing = traceLayer(chart), axes = findChild(chart, "scanView." + chart.mode + ".axes");
            const x = (xValue - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * drawing.width;
            const y = (axes.axisY.max - yValue) / (axes.axisY.max - axes.axisY.min) * drawing.height;
            const at = drawing.mapToItem(app.contentItem, x, y);
            const px = Math.floor(at.x * image.width / app.contentItem.width), py = Math.floor(at.y * image.height / app.contentItem.height);
            verify(Number.isFinite(px) && Number.isFinite(py) && px >= 0 && py >= 0 && px < image.width && py < image.height, "Independent current-point pixel coordinates are inside the actual captured plot: " + JSON.stringify({
                xValue,
                yValue,
                px,
                py,
                axes: [axes.axisX.min, axes.axisX.max, axes.axisY.min, axes.axisY.max],
                drawing: [drawing.width, drawing.height],
                image: [image.width, image.height]
            }));
            return image.pixel(px, py);
        }
        function sameRgb(actual, expected, tolerance) {
            return ["r", "g", "b"].every(channel => Math.abs(actual[channel] - expected[channel]) <= tolerance);
        }
        function assertLatestPixels(chart, shape) {
            const image = grabImage(app.contentItem), drawing = traceLayer(chart);
            const left = shape === "left";
            if (chart.mode === "map") {
                const colours = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/viridis.json")).samples;
                const rgb = index => {
                    const values = colours.find(sample => sample.index === index).rgb;
                    return Qt.rgba(values[0], values[1], values[2], 1);
                };
                for (const row of [0, 1]) {
                    verify(sameRgb(sample(image, chart, left ? 25 : 60, row), rgb(255), 3 / 255), "Every newly shown Map band draws the latest independently specified plateau at the frozen Viridis high colour");
                    verify(sameRgb(sample(image, chart, left ? 60 : 25, row), rgb(0), 3 / 255), "Every newly shown Map band has no retained pre-hide peak at its former x coordinate");
                }
            } else {
                const palette = Approved.colours(SettingsProof, "earth", "measured", 2, chart.colors.isDarkPalette);
                for (let row = 0; row < 2; ++row) {
                    const ink = Qt.rgba(parseInt(palette[row].slice(1, 3), 16) / 255, parseInt(palette[row].slice(3, 5), 16) / 255, parseInt(palette[row].slice(5, 7), 16) / 255, 1);
                    const bg = chart.colors.chartBackground;
                    const expected = Qt.rgba(bg.r + .75 * (ink.r - bg.r), bg.g + .75 * (ink.g - bg.g), bg.b + .75 * (ink.b - bg.b), 1);
                    const y = row / 2 + .25;
                    let current = false, stale = false;
                    for (let dy = -3; dy <= 3; ++dy) {
                        const shift = dy / drawing.height;
                        current = current || sameRgb(sample(image, chart, left ? 15 : 47.5, y + shift), expected, .09);
                        stale = stale || sameRgb(sample(image, chart, left ? 47.5 : 15, y + shift), expected, .09);
                    }
                    verify(current, "Every newly shown Stacked trace has ink on the latest independently specified rising edge");
                    verify(!stale, "Every newly shown Stacked trace removes the pre-hide rising edge rather than drawing cached old points");
                }
            }
        }
        function requestWork(chart) {
            const item = traceLayer(chart);
            return {
                traces: item.traceBuildCount,
                draws: item.redrawCount
            };
        }
        function inactiveWorkUnchanged(chart, before) {
            const item = traceLayer(chart), after = requestWork(chart);
            compare(after.traces, before.traces, "An inactive scan view consumes no queued reduction or line build at the actual work boundary");
            compare(after.draws, before.draws, "An inactive scan view performs no GPU-line or painted update from direct or base-class requests");
            compare(ChartBackendProof.paintedInk(item), 0, "A direct paint request on an inactive real scan layer produces no painted pixels");
        }
        function test_inactive_requests_data() {
            const rows = [];
            for (const page of ["experiment", "analysis"])
                for (const path of ["stacked-gpu", "stacked-painter", "map"])
                    for (const trigger of ["queued", "renderer", "resize"])
                        rows.push({
                            tag: page + "-" + path + "-" + trigger,
                            page,
                            path,
                            trigger,
                            mode: path === "map" ? "map" : "stacked",
                            renderer: path === "stacked-gpu" ? "gpu" : "software"
                        });
            return rows;
        }
        function test_inactive_requests(data) {
            Preferences.resetToDefaults();
            Preferences.chartHighlightSelected = false;
            Preferences.scanRenderer = data.renderer;
            Preferences.scanStackedPalette = "earth";
            Preferences.scanMapColours = "viridis";
            Preferences.scanMapSmooth = false;
            Preferences.chartSubtractBackground = true;

            app = factory.createObject(null);
            verify(app !== null, "Inactive request coverage uses the real application on each page");
            app.requestActivate();
            tryCompare(app, "active", true, 2000, "The inactive-request actor owns its actual window");
            Ui.click(test, Probe, app, "appBar.tab.home");
            const homeIndex = app.appBarCentralTabs.currentIndex;
            projectRoot = SettingsProof.copyProject(Probe.repoUrl(ExampleRoots.fixed("pd-neut-tof_ferrite-austenite-beer_joint/project")));
            Input.joint(SettingsProof, projectRoot, false, "cwl");
            prepareObservations();
            verify(Session.openProject(projectRoot), "Each inactive request starts from an independent saved joint project");
            tryCompare(Session.project.scanViews, "joint", true, 5000,
                       "Both fixed measurement banks contribute to a joint display");
            Session.project.patternDSpacing = false;
            Session.project.stackedSpacing = "separate";
            Session.project.mapDirection = "normal";

            const target = show(data.page, data.mode), item = traceLayer(target);
            const pageIndex = app.appBarCentralTabs.currentIndex;
            verify(pageIndex !== homeIndex, "The actual target page differs from the measured Home navigation index");
            compare(item.gpu, data.renderer === "gpu", "The matrix exercises the actual requested Stacked GPU, Stacked painter or Map renderer");
            verify(item.traceBuildCount >= 2 && item.redrawCount > 0, "The shown view positively reduces and draws both real datasets before inactivity is tested");
            if (data.path !== "stacked-gpu")
                verify(ChartBackendProof.paintedInk(item) > 0, "The direct-paint observer positively sees the shown painter or Map data before checking hidden silence");
            assertLatestPixels(target, "left");
            let before;
            if (data.trigger === "queued") {
                const prior = requestWork(target);
                // Exercise the new plot inputs and deactivate the page in the same GUI turn.
                editBackgrounds("right");
                verify(isPolishScheduled(item), "Actual changed data has queued this shown scan layer's polish before deactivation");
                compare(item.traceBuildCount, prior.traces, "The queued redraw has not consumed its new data before the page is deactivated");
                before = requestWork(target);
                // Real application navigation state, changed in this same GUI turn.
                // Unlike pointer helpers this cannot pump a frame before hiding.
                app.appBarCentralTabs.currentIndex = homeIndex;
                verify(!target.shown, "The actual page binding deactivates the queued view before its next frame");
                item.ensurePolished();
                frame();
            } else {
                Ui.click(test, Probe, app, "appBar.tab.home");
                settle();
                verify(!target.shown, "The real page is inactive before renderer and base-geometry requests");
                before = requestWork(target);
                reload("right");
                if (data.trigger === "renderer") {
                    Preferences.scanRenderer = data.renderer === "gpu" ? "software" : "gpu";
                    item.update();
                    frame();
                    inactiveWorkUnchanged(target, before);
                    Preferences.scanRenderer = data.renderer;
                    item.update();
                    frame();
                    inactiveWorkUnchanged(target, before);
                    const otherMode = data.mode === "map" ? "stacked" : "map";
                    target.mode = otherMode;
                    compare(item.mode, otherMode, "The public chart mode change reaches its actual hidden layer before the direct update");
                    item.update();
                    frame();
                    inactiveWorkUnchanged(target, before);
                    target.mode = data.mode;
                    item.update();
                    frame();
                } else {
                    const width = app.width, oldPlotWidth = item.width;
                    app.width = width + 73;
                    tryVerify(() => Math.abs(item.width - oldPlotWidth) > 1, 3000, "The actual hidden painted item receives a real base-class geometry change");
                    frame();
                    inactiveWorkUnchanged(target, before);
                    app.width = width;
                    tryVerify(() => Math.abs(item.width - oldPlotWidth) < 1, 3000, "The hidden geometry returns to its prior extent before activation");
                    frame();
                }
            }
            tryVerify(() => !Session.project.calculating, 15000, "Latest data and its calculation settle while the affected view remains inactive");
            verify(!target.shown, "Every work-boundary observation occurs while the real page remains unshown");
            item.ensurePolished();
            item.update();
            frame();
            inactiveWorkUnchanged(target, before);
            const resumed = show(data.page, data.mode);
            compare(resumed, target, "Activation reuses the same page-owned item with its deferred dirty data");
            const after = requestWork(target);
            compare(after.traces - before.traces, 2, "Activation reduces the latest data exactly once for each independently supplied dataset");
            verify(after.draws > before.draws, "Activation positively performs the deferred actual drawing");
            assertLatestPixels(target, "right");
            frame();
            frame();
            compare(item.traceBuildCount, after.traces, "Unchanged frames do not repeat a deferred reduction or line build");
            compare(item.redrawCount, after.draws, "Unchanged frames do not repeat deferred GPU-line or painted updates");
            console.log("INACTIVE_REQUEST " + JSON.stringify({
                page: data.page,
                path: data.path,
                trigger: data.trigger,
                before,
                after,
                datasets: 2
            }));
        }
        function test_hidden_views_data() {
            const rows = [];
            for (const page of ["experiment", "analysis"])
                for (const mode of ["stacked", "map"])
                    rows.push({
                        tag: page + "-" + mode,
                        page,
                        mode
                    });
            return rows;
        }
        function test_hidden_views(data) {
            Preferences.resetToDefaults();
            Preferences.chartHighlightSelected = false;
            Preferences.scanRenderer = "gpu";
            Preferences.scanStackedPalette = "earth";
            Preferences.scanMapColours = "viridis";
            Preferences.scanMapSmooth = false;
            Preferences.chartSubtractBackground = true;

            app = factory.createObject(null);
            verify(app !== null, "The redraw rule is exercised in the actual Main application");
            app.requestActivate();
            tryCompare(app, "active", true, 2000, "Actual page and tab navigation reaches the active window");
            projectRoot = SettingsProof.copyProject(Probe.repoUrl(ExampleRoots.fixed("pd-neut-tof_ferrite-austenite-beer_joint/project")));
            Input.joint(SettingsProof, projectRoot, false, "cwl");
            prepareObservations();
            verify(Session.openProject(projectRoot), "The hidden-redraw gate opens an independent two-experiment joint project");
            tryCompare(Session.project.scanViews, "joint", true, 5000,
                       "Both fixed measurement banks contribute to a joint display");
            Session.project.patternDSpacing = false;
            Session.project.stackedSpacing = "separate";
            Session.project.mapDirection = "normal";

            for (const name of ["experiment", "analysis"])
                for (const mode of ["stacked", "map"])
                    charts.push(show(name, mode));
            compare(new Set(charts).size, 4, "All four actual Stacked and Map views are instantiated and warmed on both pages");
            let target = show(data.page, data.mode);
            assertLatestPixels(target, "left");
            for (const context of ["page", "tab"]) {
                if (context === "page")
                    Ui.click(test, Probe, app, "appBar.tab.home");
                else
                    Ui.click(test, Probe, app, "mainArea.tab.pattern");
                settle();
                const before = work();
                reload("middle");
                assertHiddenUnchanged(before, target);
                reload(context === "page" ? "right" : "left");
                assertHiddenUnchanged(before, target);
                // The view is still hidden after more completed frames than the edits require.
                frame();
                frame();
                assertHiddenUnchanged(before, target);
                target = show(data.page, data.mode);
                const targetIndex = charts.indexOf(target);
                verify(targetIndex >= 0, "Reopening uses the warmed production view rather than replacing it with an empty one");
                const after = work();
                for (let index = 0; index < charts.length; ++index)
                    compare(after[index] - before[index], index === targetIndex ? 2 : 0, "Only the newly shown view builds exactly once per current dataset; all other hidden scan layers remain idle");
                assertLatestPixels(target, context === "page" ? "right" : "left");
                frame();
                frame();
                compare(traceLayer(target).traceBuildCount, after[targetIndex], "Further unchanged frames do not repeat the deferred trace build");
                console.log("HIDDEN_REDRAW " + JSON.stringify({
                    page: data.page,
                    mode: data.mode,
                    context,
                    before,
                    after,
                    datasets: 2
                }));
            }
        }
    }
}
