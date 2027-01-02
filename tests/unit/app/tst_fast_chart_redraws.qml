// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtQuick.Window
import QtTest
import edi.app
import EdiAcceptance 1.0
import ChartBackendAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Globals as Globals
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import "../../fixtures/scan_views/input.js" as Input
import "../../system/app/RendererPath.js" as RendererPath

Item {
    id: surface
    width: 1280
    height: 768
    Component {
        id: scanFactory
        ScanViewChart {
            width: 1100
            height: 650
            shown: false
        }
    }
    Component {
        id: appFactory
        Main {
            visible: true
        }
    }
    Component {
        id: emptyFactory
        EmptyStateLabel {
            text: "No structure loaded"
        }
    }
    TestCase {
        id: test
        name: "FastChartRedraws"
        when: windowShown
        property var chart: null
        property var app: null
        property int frames: 0
        property var adaptiveDraws: []
        Connections {
            target: Session.project ? Session.project.fit : null
            function onScanShownFileChanged() {
                const fit = Session.project.fit;
                if (fit.running && fit.scanShownFile)
                    test.adaptiveDraws.push({
                        file: fit.scanShownFile,
                        ms: Date.now()
                    });
            }
        }
        Connections {
            target: surface.Window.window
            function onFrameSwapped() {
                test.frames += 1;
            }
        }
        function cleanup() {
            if (Session.project && Session.project.fit.running) {
                Session.project.fit.cancel();
                tryCompare(Session.project.fit, "running", false, 10000, "The chart actor stops its real scan before closing the project");
            }
            if (chart && !app)
                chart.destroy();
            chart = null;
            if (app) {
                app.close();
                app.destroy();
            }
            app = null;
            Session.closeProject();
            Preferences.resetToDefaults();
        }
        function settled(item) {
            if (app)
                app.update();
            else
                surface.Window.window.update();
            verify(waitForPolish(item) && waitForRendering(item), "Chart acceptance observes a completed production frame");
        }
        function open(mode, count = 3, observeFrame = settled) {
            Preferences.resetToDefaults();
            Style.Colors.theme = Style.Colors.LightTheme;
            const location = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/scan_template/project"));
            Input.dense(SettingsProof, location, false, count);
            for (let row = 0; row < count; ++row) {
                const text = "XYDATA independent triangle\nTEMP " + (100 + row * 7) + "\n10 0 1\n40 255 1\n80 0 1\n";
                verify(SettingsProof.write(location, "experiments/d20_scan/row_" + String(row).padStart(3, "0") + ".dat", text), "The placement fixture writes independently specified unequal x knots");
            }
            verify(Session.openProject(location), "Chart acceptance opens its private analytic scan project");
            chart = scanFactory.createObject(surface, {
                project: Session.project,
                mode: mode
            });
            verify(chart !== null, "Chart acceptance creates the production scan view");
            chart.shown = true;
            tryCompare(chart.scan, "count", count, 8000, "The index includes each independently generated pattern");
            if (count < 324)
                tryCompare(chart.scan, "loaded", count, 8000, "Every pattern in the small scan loads before measuring its drawing");
            else
                tryVerify(() => chart.scan.loaded > 0 && chart.scan.pending === 0, 8000,
                          "ADR-0102: the dense scan loads the patterns needed by its visible stack");
            observeFrame(chart);
        }
        function named(name) {
            const found = findChild(chart, "scanView." + chart.mode + "." + name);
            verify(found !== null, "The production scan view exposes its existing " + name + " control");
            return found;
        }
        function choose(box, value) {
            const entries = Array.from(box.model);
            const index = entries.findIndex(entry => String(entry).replace(/\s/g, "").toLowerCase() === value.toLowerCase());
            verify(index >= 0, "The actual selector offers the required relative choice " + value);
            box.currentIndex = index;
            box.activated(index);
            settled(chart);
        }
        function closeEnough(actual, expected, message) {
            verify(Number.isFinite(actual) && Math.abs(actual - expected) < 0.00001, "Relative placement matches the independent formula: " + message + "; actual=" + actual + "; expected=" + expected);
        }
        function test_gpu_backend() {
            open("stacked");
            const layer = named("layer");
            verify(ChartBackendProof.gpu(layer), "The real chart capture runs on an actual GPU rendering API");
            ChartBackendProof.watch(layer);
            settled(layer);
            tryVerify(() => ChartBackendProof.facts(layer).api !== undefined, 1000, "The default-renderer witness reads Qt's actual backend after a completed frame");
            const observed = ChartBackendProof.facts(layer);
            if (observed.api === "OpenGL")
                verify(observed.renderer.length > 0, "The default-renderer witness reads Qt's actual OpenGL renderer");
            RendererPath.check(test, ChartBackendProof, layer, RendererPath.effectiveGpu(observed, "auto"), () => settled(layer));
        }
        function test_adaptive_is_retained() {
            Preferences.resetToDefaults();
            const location = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20_scan-162f/project"));
            verify(Session.openProject(location), "Adaptive acceptance opens a private copy of the saved 162-file scan");
            const win = window();
            Ui.click(test, Probe, win, "appBar.tab.analysis");
            Ui.click(test, Probe, win, "sideBar.tab.settings");
            Ui.expandGroup(test, Probe, win, "group.patternUpdates");
            const selector = Ui.control(Probe, win, "analysis.patternUpdates");
            verify(selector !== null, "The Analysis Settings page retains its real pattern-update selector");
            Ui.scrollIntoView(selector);
            Ui.click(test, Probe, win, "analysis.patternUpdates");
            tryCompare(selector.popup, "opened", true, 1000, "The pattern-update choices open through actual pointer input");
            const choices = Array.from(selector.model);
            compare(selector.currentText, "Adaptive", "The real selector identifies the declared default before the saved-mode round trip");
            const defaultMode = Preferences.scanPatternUpdates;
            const adaptive = choices.indexOf("Adaptive"), every = choices.indexOf("Every pattern, fit waits for the display");
            verify(adaptive >= 0 && every >= 0 && adaptive !== every, "Adaptive remains a distinct selectable choice alongside Every pattern, fit waits for the display");
            mouseMove(win.contentItem, win.width - 1, win.height - 1);
            verify(SettingsProof.key(selector, Qt.Key_Home), "The open pattern-update selector receives Home through its actual window");
            for (let i = 0; i < every; ++i)
                verify(SettingsProof.key(selector, Qt.Key_Down), "The real selector navigates to fit waits independently of its menu position");
            verify(SettingsProof.key(selector, Qt.Key_Return), "The open pattern-update selector commits Every pattern through real keyboard input");
            tryCompare(Session.project.fit, "patternUpdates", 0, 1000, "Real keyboard input can choose Every pattern before returning to Adaptive");
            Ui.click(test, Probe, win, "analysis.patternUpdates");
            mouseMove(win.contentItem, win.width - 1, win.height - 1);
            verify(SettingsProof.key(selector, Qt.Key_Home), "The reopened pattern-update selector receives Home through its actual window");
            for (let i = 0; i < adaptive; ++i)
                verify(SettingsProof.key(selector, Qt.Key_Down), "The open pattern-update selector receives each real navigation key");
            verify(SettingsProof.key(selector, Qt.Key_Return), "The open pattern-update selector commits Adaptive through real keyboard input");
            tryCompare(selector, "currentText", "Adaptive", 1000, "Real keyboard input selects Adaptive after Every pattern");
            tryCompare(Session.project.fit, "patternUpdates", defaultMode, 1000, "The selected Adaptive choice reaches the actual fit worker");
            tryCompare(Preferences, "scanPatternUpdates", defaultMode, 1000, "Adaptive remains a machine setting");
            const project = Session.project, fit = project.fit;
            tryVerify(() => !project.calculating && Probe.datasetReady(project), 10000, "The saved scan's first pattern is ready before starting Adaptive");
            compare(fit.scanTotal, 162, "Adaptive behaviour uses every independently saved input file");
            adaptiveDraws = [];
            fit.start();
            tryCompare(fit, "running", true, 1000, "Adaptive starts a real sequential fit");
            tryCompare(fit, "running", false, 65000, "Adaptive completes without waiting for every pattern drawing");
            compare(fit.scanFitted, 162, "Adaptive retains all fitted files rather than dropping scientific work");
            compare(fit.outcome, "success", "The full Adaptive scan completes successfully");
            verify(adaptiveDraws.length >= 2 && adaptiveDraws.length < 162, "Adaptive draws changing files during a fast scan and coalesces intermediate files");
            const files = adaptiveDraws.map(row => row.file);
            verify(new Set(files).size === files.length, "Adaptive never replays an older drawn scan file");
            verify(files.every((file, index) => index === 0 || files[index - 1] < file), "Adaptive follows the saved scan's independent ascending filename order");
            for (let i = 1; i < adaptiveDraws.length; ++i)
                verify(adaptiveDraws[i].ms - adaptiveDraws[i - 1].ms >= 500, "ADR-0029 keeps at least half a second between live Adaptive pattern drawings");
            tryCompare(project, "currentExperimentIndex", 161, 10000, "Adaptive still settles on the last independently enumerated scan file");
            tryVerify(() => !project.calculating && Probe.datasetReady(project), 10000, "The final Adaptive pattern finishes loading after the scan ends");
            settled(win.contentItem);
        }
        function mainScanColours() {
            const rows = SettingsProof.repoText("data/palettes/main.tsv").trim().split("\n").slice(1);
            // ADR-0084 reserves positions 2–4 for structures before assigning the third dataset.
            return [0, 1, 5].map(position => rows[position].split("\t")[2].toLowerCase());
        }
        function test_placement_data() {
            return [1, 3, 324].map(n => ({
                        tag: String(n),
                        n: n
                    }));
        }
        function test_placement(data) {
            open("stacked", data.n);
            const spacing = named("toolbar.spacing"), layer = named("layer"), axes = named("axes");
            compare(spacing.currentText, "Wide", "New Stacked views default to the approved Wide spacing");
            const selected = Math.floor(data.n / 2);
            if (data.n === 324)
                Session.project.currentExperimentIndex = selected;
            for (let step = 0; step < 5; ++step) {
                spacing.currentIndex = step;
                spacing.activated(step);
                settled(chart);
                const share = step / 4, margin = chart.em / (2 * layer.height);
                const plotShare = 1 - 2 * margin, height = plotShare * (1 - share + share / data.n);
                closeEnough(axes.axisY.min, 0, "The unzoomed Stacked axis starts at zero plot share");
                closeEnough(axes.axisY.max, 1, "The unzoomed Stacked axis ends at one plot share");
                for (let i = 0; i < data.n; ++i) {
                    closeEnough(layer.rowOf(i), margin + i * share * plotShare / data.n, "Every baseline obeys the spacing rule with a half-em plot margin");
                }
                function checkPeaks(rows) {
                    for (const i of rows) {
                        closeEnough(layer.peakOf(i) - layer.rowOf(i), height, "Each drawn triangle has the independently specified spacing height");
                        if (step === 4 && i + 1 < data.n)
                            verify(layer.peakOf(i) <= layer.rowOf(i + 1) + .00001, "Separate leaves adjacent traces nonoverlapping");
                    }
                }
                if (data.n < 324) {
                    checkPeaks(Array.from({ length: data.n }, (_, i) => i));
                    closeEnough(layer.peakOf(data.n - 1), 1 - margin, "The complete stack leaves a half-em clear above its highest peak");
                    continue;
                }
                // ADR-0041 retains the two end rows and distributes the remaining screen
                // slots evenly between them. At Overlay the coincident baselines follow file order.
                const slots = Math.min(256, Math.max(2, Math.floor(layer.height / 12)));
                const expected = Array.from({ length: slots }, (_, i) => {
                    const row = Math.floor(i * (data.n - 1) / (slots - 1));
                    return step === 0 ? row : data.n - 1 - row;
                });
                if (!expected.includes(selected))
                    expected.push(selected);
                tryVerify(() => chart.scan.pending === 0 && expected.every(row => Number.isFinite(layer.peakOf(row))),
                          8000, "Every independently expected screen row draws after demand settles at spacing " + spacing.currentText);
                checkPeaks(expected);
                if (step !== 4)
                    continue;
                // The renderer caps unzoomed drawing. View every group of separate traces so all of their peaks are checked.
                for (let first = 0; first < data.n; first += 24) {
                    const end = Math.min(first + 24, data.n);
                    // Put both bounds between baselines so equivalent arithmetic cannot put a row just outside.
                    const rowHeight = plotShare / data.n;
                    chart.zoomY = [margin + rowHeight * (first - .25), margin + rowHeight * (end + .25)];
                    tryVerify(() => axes.axisY.min === chart.zoomY[0] && axes.axisY.max === chart.zoomY[1]
                                  && chart.scan.pending === 0 && Array.from({ length: end - first }, (_, i) => layer.peakOf(first + i)).every(Number.isFinite),
                              8000, "Every pattern in the selected span loads and draws its peak: " + first + " to " + (end - 1));
                    checkPeaks(Array.from({ length: end - first }, (_, i) => first + i));
                }
                closeEnough(layer.peakOf(data.n - 1), 1 - margin, "The final visible group leaves a half-em clear above the highest peak");
            }
        }

        function test_exact_edge_zoom_keeps_every_trace() {
            const total = 324, first = 264, count = 24;
            const draw = item => tryVerify(Ui.kept(() => {
                surface.Window.window.update();
                return waitForPolish(item, 250) && waitForRendering(item, 250);
            }), 5000, "The Stacked view paints the settled frame at the requested edge");
            open("stacked", total, draw);
            choose(named("toolbar.spacing"), "Separate");
            const layer = named("layer"), axes = named("axes");
            // ADR-0041: Separate uses equal steps inside the half-em margin.
            const margin = chart.em / (2 * layer.height), plot = 1 - 2 * margin;
            const requested = margin + plot * first / total;
            const top = margin + plot * (first + count - .5) / total;
            const span = Array.from({length: count}, (_, i) => first + i);
            const missing = () => span.filter(row => !Number.isFinite(layer.peakOf(row)));
            const zoom = (low) => {
                chart.zoomY = [low, top];
                tryVerify(() => axes.axisY.min === low && axes.axisY.max === top, 3000,
                          "The Stacked view publishes the requested zoom without rounding its ends");
                draw(layer);
            };
            zoom(requested - plot / (2 * total));
            tryVerify(() => chart.scan.pending === 0 && missing().length === 0, 8000,
                      "All authored traces in the span are loaded inside the view");
            const placed = layer.rowOf(first);
            closeEnough(placed, requested, "Separate places the baseline at its authored rank inside ADR-0041's margin");
            const highlight = Preferences.chartHighlightSelected;
            try {
                Preferences.chartHighlightSelected = false;
                zoom(placed);
                verify(layer.yMin === placed, "The renderer receives the exact placed baseline as its lower edge");
                tryCompare(chart.scan, "pending", 0, 8000, "The exact view finishes any reads");
                draw(layer);
                compare(missing(), [], "The exact edge keeps all traces in the span");

                const frame = grabImage(chart);
                const paper = chart.colors.chartBackground, colour = layer.colourOf(first);
                const channels = ["r", "g", "b"];
                const expected = channels.map(channel => .75 * colour[channel] + .25 * paper[channel]);
                verify(channels.some((channel, i) => Math.abs(expected[i] - paper[channel]) > 16 / 255),
                       "The edge trace colour is distinguishable from its paper within the pixel tolerance");
                let traced = 0;
                for (const x of [24, 27, 30, 33, 36]) {
                    const y = placed + (plot / total) * (x - 10) / 30; // Authored rise from 10° to 40°.
                    const point = layer.mapToItem(chart, (x - layer.xMin) / (layer.xMax - layer.xMin) * layer.width,
                                                  (layer.yMax - y) / (layer.yMax - layer.yMin) * layer.height);
                    const column = Math.floor(point.x * frame.width / chart.width);
                    const row = Math.floor(point.y * frame.height / chart.height);
                    if ([-2, -1, 0, 1, 2].some(dy => {
                        const pixel = frame.pixel(column, row + dy);
                        return channels.every((channel, i) => Math.abs(pixel[channel] - expected[i]) <= 8 / 255);
                    }))
                        ++traced;
                }
                verify(traced >= 3, "The exact-edge triangle paints its Stacked colour along the authored rise: " + traced);
            } finally {
                Preferences.chartHighlightSelected = highlight;
            }
            // The independently calculated zoom edge can land one rounding step away from the placed baseline.
            if (placed !== requested) {
                zoom(requested);
                tryCompare(chart.scan, "pending", 0, 8000, "The near-edge view finishes any reads");
                draw(layer);
                compare(missing(), [], "The span keeps the trace whose baseline is one rounding step beside the edge");
            }
        }

        function test_wheel_reaches_last_dataset_data() {
            return ["experiment", "analysis"].map(page => ({
                        tag: page,
                        page
                    }));
        }
        function test_wheel_reaches_last_dataset(data) {
            open("stacked", 12);
            chart.destroy();
            chart = null;
            const win = window();
            Ui.click(test, Probe, win, "appBar.tab." + data.page);
            tryVerify(() => pageReady(data.page) && !Ui.moving(win.contentItem), 3000, "Wheel navigation reaches the actual settled Experiment or Analysis page");
            const body = pageBody(data.page);
            const tab = Array.from(body.mainTabs).find(item => item.text === "Stacked");
            verify(tab !== undefined && tab.enabled, "Both pages expose the actual Stacked chart tab");
            Ui.click(test, Probe, win, tab.objectName);
            tryVerify(() => tab.checked && !Ui.moving(win.contentItem), 2000, "Real tab input exposes the settled Stacked chart");
            chart = Render.descendants(body).find(item => item.objectName === "scanView.stacked" && item.visible && item.shown);
            verify(chart !== undefined, "Wheel reachability observes the live page-owned Stacked chart");
            tryCompare(chart.scan, "loaded", 12, 8000, "Every independently supplied triangle is loaded on the shown page");
            choose(named("toolbar.spacing"), "Separate");
            chart.zoomY = [0, .25];
            settled(chart);
            const axes = named("axes"), pointer = named("pointer"), layer = named("layer");
            tryVerify(() => axes.axisY.min === 0 && axes.axisY.max === .25, 2000,
                      "The zoom animation settles at the lower quarter before wheel input");
            function scrollTo(direction, bottom) {
                for (let step = 0; step < 35 && Math.abs(axes.axisY.min - bottom) >= 1e-6; ++step) {
                    mouseWheel(pointer, pointer.width / 2, pointer.height / 2, 0, direction * 120);
                    tryVerify(() => axes.axisY.min === chart.zoomY[0] && axes.axisY.max === chart.zoomY[1], 2000,
                              "Each wheel movement settles before sending another one");
                }
                closeEnough(axes.axisY.min, bottom, "Wheel input reaches the end of the stack");
                closeEnough(axes.axisY.max - axes.axisY.min, .25, "Wheel input preserves a quarter-height viewport");
            }
            scrollTo(1, .75);
            const margin = chart.em / (2 * layer.height), plotShare = 1 - 2 * margin;
            closeEnough(layer.peakOf(11) - layer.rowOf(11), plotShare / 12, "Wheel scrolling preserves the last trace's specified height inside the plot margins");
            const x = (25 - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * pointer.width;
            const y = (axes.axisY.max - (margin + plotShare * 11.5 / 12)) / (axes.axisY.max - axes.axisY.min) * pointer.height;
            mouseClick(pointer, x, y);
            tryCompare(Session.project, "currentExperimentIndex", 11, 1500, "The last independently placed triangle is selectable by real pointer input after wheel scrolling");
            scrollTo(-1, 0);
        }
        function test_joint_exclusions_follow_placement_data() {
            return ["gpu", "software"].map(renderer => ({
                        tag: renderer,
                        renderer
                    }));
        }
        function test_joint_exclusions_follow_placement(data) {
            Preferences.resetToDefaults();
            Preferences.chartHighlightSelected = false;
            Preferences.scanRenderer = data.renderer;
            Style.Colors.theme = Style.Colors.LightTheme;
            const location = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-tof_ferrite-austenite-beer_joint/project"));
            Input.joint(SettingsProof, location, false);
            const bands = [[1213, 1513], [5481, 6231]];
            for (const [row, name] of [[0, "expt_n2"], [1, "expt_s2"]]) {
                const file = "experiments/" + name + ".edi";
                const old = SettingsProof.text(location, file);
                const changed = old.replace(/loop_\n_excluded_region\.id[\s\S]*?\n\n/, "loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n1 " + bands[row].join(" ") + "\n\n");
                verify(changed !== old && SettingsProof.write(location, file, changed), "Each independent joint experiment receives its own distinct native excluded interval");
            }
            verify(Session.openProject(location), "Joint exclusion placement opens the independently authored real two-bank project");
            chart = scanFactory.createObject(surface, {
                project: Session.project,
                mode: "stacked",
                shown: true
            });
            verify(chart !== null, "Joint exclusion pixels come from the production Stacked component");
            tryCompare(chart.scan, "loaded", 2, 8000, "Both distinct joint experiments load before checking their exclusion extents");
            const layer = named("layer"), axes = named("axes");
            tryCompare(layer, "gpu", data.renderer === "gpu", 2000, "The joint exclusion matrix exercises the actual GPU and painter Stacked paths");
            const selector = named("toolbar.xaxis");
            if (chart.scan.dShown) {
                selector.currentIndex = 0;
                selector.activated(0);
                tryCompare(chart.scan, "dShown", false, 2000, "The independent native exclusion intervals use the native TOF axis");
            }
            for (const placement of [
                {
                    spacing: "Separate",
                    spans: [[0, .5], [.5, 1]]
                },
                {
                    spacing: "Medium",
                    spans: [[0, .75], [.25, 1]]
                }
            ]) {
                choose(named("toolbar.spacing"), placement.spacing);
                chart.zoomY = [-.1, 1.1];
                const sample = (image, x, y) => {
                    const at = layer.mapToItem(chart, (x - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * layer.width, (axes.axisY.max - y) / (axes.axisY.max - axes.axisY.min) * layer.height);
                    return String(image.pixel(Math.floor(at.x * image.width / chart.width), Math.floor(at.y * image.height / chart.height)));
                };
                settled(chart);
                tryVerify(() => axes.axisY.min === -.1 && axes.axisY.max === 1.1, 2000,
                          "The enlarged range settles before sampling excluded pixels");
                const full = grabImage(chart);
                const margin = chart.em / (2 * layer.height), plotShare = 1 - 2 * margin;
                for (let row = 0; row < 2; ++row) {
                    const x = (bands[row][0] + bands[row][1]) / 2;
                    const plainX = row === 0 ? bands[row][0] - 100 : bands[row][1] + 100;
                    const span = placement.spans[row].map(value => margin + plotShare * value);
                    for (const y of [span[0] + .035, (span[0] + span[1]) / 2, span[1] - .035])
                        compare(sample(full, x, y), sample(full, plainX, y), "Stacked excluded ranges never tint the empty vertical span above the curve");
                    let dimmed = false;
                    for (let dy = -3; dy <= 3; ++dy) {
                        const y = span[0] + dy * (axes.axisY.max - axes.axisY.min) / layer.height;
                        dimmed = dimmed || sample(full, x, y) !== sample(full, plainX, y);
                    }
                    verify(dimmed, "Each experiment's excluded curve is dimmed at its independently placed baseline");
                }
            }
        }
        function test_highlight_data() {
            return ["stacked", "map"].map(mode => ({
                        tag: mode,
                        mode: mode
                    }));
        }
        function test_highlight(data) {
            open(data.mode);
            const toggle = named("toolbar.highlight");
            verify(Preferences.chartHighlightSelected && toggle.checked, "Powder uses the single-crystal highlight setting, enabled by default");
            const layer = named("layer"), axes = named("axes");
            compare(layer.highlight, true, "The default highlight preference reaches the active scan layer");
            closeEnough(layer.faded, 0.3, "The active scan layer uses the shared thirty-percent fade");
            Session.project.currentExperimentIndex = 1;
            if (data.mode === "stacked") {
                choose(named("toolbar.spacing"), "Separate");
            } else {
                const rows = named("toolbar.rows");
                choose(rows, rows.order);
            }
            settled(chart);
            const highlightedMapLabel = data.mode === "map" ? selectedScanLabel("map") : null;
            if (highlightedMapLabel) {
                verify(chart.rowLabels, "The Map's file-order choice shows its labelled bands");
                const hex = mainScanColours()[1];
                tryCompare(highlightedMapLabel, "textColor", Qt.color(hex), 1500,
                           "The highlighted Map dataset label keeps its own colour");
                tryVerify(() => Render.texts(highlightedMapLabel).some(item => item.visible && item.opacity > 0 &&
                    item.text === chart.scan.rowText(1) && item.font.styleName !== "Bold" && Qt.colorEqual(item.color, Qt.color(hex))),
                          1500, "The highlighted Map renders its selected name in the dataset colour and ordinary weight");
            }
            const before = grabImage(surface);
            mouseClick(toggle, toggle.width / 2, toggle.height / 2);
            tryCompare(Preferences, "chartHighlightSelected", false, 1000, "Actual toolbar input writes the one shared highlight preference");
            compare(layer.highlight, false, "Disabling highlight reaches the active scan layer");
            settled(chart);
            const equal = grabImage(surface);
            verify(!before.equals(equal), "Disabling highlight changes actual rendered ink rather than only a preference");
            const background = chart.colors.chartBackground;
            function sample(image, x, y) {
                const point = layer.mapToItem(surface, x, y);
                return image.pixel(Math.floor(point.x * image.width / surface.width), Math.floor(point.y * image.height / surface.height));
            }
            function distance(colour) {
                return Math.sqrt(["r", "g", "b"].reduce((sum, channel) => sum + Math.pow(colour[channel] - background[channel], 2), 0));
            }
            const stacked = data.mode === "stacked";
            for (let row = 0; row < 3; ++row) {
                let best = null;
                // Follow the fixture's line between its 10° and 40° knots. Its antialiased stroke can fall between
                // pixels at one x position, so compare the same strongest pixel in both frames.
                const base = stacked ? layer.rowOf(row) : chart.scan.rowOf(row);
                for (const angle of stacked ? [24, 27, 30, 33, 36] : [40]) {
                    const level = stacked ? base + (layer.peakOf(row) - base) * (angle - 10) / 30 : base;
                    const py = (axes.axisY.max - level) / (axes.axisY.max - axes.axisY.min) * layer.height;
                    const x = (angle - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * layer.width;
                    for (let dy = -3; dy <= 3; ++dy) {
                        const y = Math.max(2, Math.min(layer.height - 3, Math.round(py) + dy));
                        const ink = distance(sample(equal, x, y));
                        if (best === null || ink > best.ink)
                            best = { x: x, y: y, ink: ink };
                    }
                }
                verify(best !== null && best.ink > .05, "Every independently supplied pattern has actual visible ink with highlight disabled");
                if (!stacked) {
                    // The Map keeps each band's full gradient colour. Only its selected label changes.
                    compare(sample(before, best.x, best.y), sample(equal, best.x, best.y),
                            "Map highlighting keeps every intensity band's colour exactly the same");
                    continue;
                }
                const ratio = distance(sample(before, best.x, best.y)) / best.ink;
                if (row === 1)
                    verify(ratio > 1.1 && ratio < 1.5, "Highlight draws the selected Stacked line at full opacity");
                else {
                    verify(ratio > 0 && ratio < .5, "Unselected patterns recede below half the normal rendered ink");
                    const faded = sample(before, best.x, best.y);
                    verify(Math.max(faded.r, faded.g, faded.b) - Math.min(faded.r, faded.g, faded.b) <= 3 / 255, "Unselected Stacked curves use the owner's disabled neutral colour");
                }
            }
            if (data.mode === "stacked") {
                choose(named("toolbar.spacing"), "Overlay");
                mouseClick(toggle, toggle.width / 2, toggle.height / 2);
                tryCompare(Preferences, "chartHighlightSelected", true, 1000, "Real toolbar input restores highlighting for the overlap witness");
                settled(chart);
                const hex = mainScanColours()[1];
                const expected = [1, 3, 5].map(start => parseInt(hex.substr(start, 2), 16) / 255);
                const peak = layer.peakOf(1), base = layer.rowOf(1);
                const overlap = grabImage(surface);
                let error = Infinity, nearest = null;
                // Sample along the first side of the triangle so subpixel placement cannot hide the line's colour.
                for (const angle of [24, 27, 30, 33, 36]) {
                    const x = (angle - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * layer.width;
                    const value = base + (peak - base) * (angle - 10) / 30;
                    const y = (axes.axisY.max - value) / (axes.axisY.max - axes.axisY.min) * layer.height;
                    for (let dy = -3; dy <= 3; ++dy) {
                        const pixel = sample(overlap, x, Math.max(1, Math.min(layer.height - 2, y + dy)));
                        const difference = Math.max(...["r", "g", "b"].map((channel, index) => Math.abs(pixel[channel] - expected[index])));
                        if (difference < error) {
                            nearest = pixel;
                            error = difference;
                        }
                    }
                }
                verify(error <= 3 / 255, "The selected middle dataset is drawn on top in its palette colour: expected " + hex + ", nearest " + nearest);
                mouseClick(toggle, toggle.width / 2, toggle.height / 2);
                tryCompare(Preferences, "chartHighlightSelected", false, 1000, "The overlap witness restores equal-dataset rendering before row selection");
                choose(named("toolbar.spacing"), "Separate");
            }
            compare(findChild(chart, "scanView." + data.mode + ".current"), null, "The retired selected-pattern rectangle has no remaining runtime instance");
            Session.project.currentExperimentIndex = 1;
            settled(chart);
            const label = selectedScanLabel(data.mode);
            if (highlightedMapLabel)
                compare(label, highlightedMapLabel, "The same visible Map band label changes its mark when Highlight is switched off");
            const segments = Array.from(label.segments).filter(segment => typeof segment.text === "string" && segment.text !== "" && segment.bold === true);
            verify(segments.length > 0, "The selected IconLine declares a nonempty bold text segment");
            const selectedHex = mainScanColours()[1];
            const selectedColour = data.mode === "map" ? Style.Colors.themeAccent : Qt.rgba(parseInt(selectedHex.slice(1, 3), 16) / 255, parseInt(selectedHex.slice(3, 5), 16) / 255, parseInt(selectedHex.slice(5, 7), 16) / 255, 1);
            compare(label.textColor, selectedColour, "The selected IconLine uses its dataset colour on Stacked and the accent on Map");
            const bold = Render.texts(label).find(item => item.opacity > 0 && segments.some(segment => segment.text === item.text) && item.font.family === Style.Fonts.ptSansBold.name && item.font.styleName === "Bold");
            verify(bold !== undefined, "The selected dataset's visible text uses the loaded bold font family and style");
            tryCompare(bold, "color", selectedColour, 1500, "The selected dataset text reaches its approved view colour");
            const pointer = named("pointer");
            const row = data.mode === "map" ? chart.scan.rowOf(2) : layer.rowOf(2) + (layer.peakOf(2) - layer.rowOf(2)) * 2 / 3;
            const x = (30 - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * pointer.width;
            const y = (axes.axisY.max - row) / (axes.axisY.max - axes.axisY.min) * pointer.height;
            mouseMove(pointer, x, y);
            const hover = named("hover");
            tryVerify(() => hover.visible && named("hover.name").segments.some(piece => piece.text === chart.scan.rowText(2)), 1500, "Actual plot hover names the independently targeted dataset");
            mouseClick(pointer, x, y);
            tryCompare(Session.project, "currentExperimentIndex", 2, 1000, "Actual plot input selects the dataset at its independently observed row");
        }
        function selectedScanLabel(mode) {
            const labels = Render.descendants(chart).filter(item => item.objectName === "scanView." + mode + ".rowLabel.1"
                && item.visible && item.opacity > 0 && item.width > 0 && item.height > 0);
            compare(labels.length, 1, "Exactly one visible label names the selected dataset");
            return labels[0];
        }
        function test_hover_tooltip_data() {
            return ["stacked", "map"].map(mode => ({
                        tag: mode,
                        mode: mode
                    }));
        }
        function test_hover_tooltip(data) {
            open(data.mode);
            const layer = named("layer"), axes = named("axes"), pointer = named("pointer");
            if (data.mode === "stacked") {
                choose(named("toolbar.spacing"), "Separate");
            }
            for (const pose of [
                {
                    x: 30,
                    row: 1
                },
                {
                    x: 60,
                    row: 2
                },
                {
                    x: 20,
                    row: 0
                }
            ]) {
                const share = pose.x <= 40 ? (pose.x - 10) / 30 : (80 - pose.x) / 40;
                const value = data.mode === "map" ? chart.scan.rowOf(pose.row) : layer.rowOf(pose.row) + (layer.peakOf(pose.row) - layer.rowOf(pose.row)) * share;
                const x = (pose.x - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * pointer.width;
                const y = (axes.axisY.max - value) / (axes.axisY.max - axes.axisY.min) * pointer.height;
                mouseMove(pointer, x, y);
                const tooltip = named("hover");
                tryVerify(() => tooltip.visible && named("hover.name").segments.some(piece => piece.text === chart.scan.rowText(pose.row)), 2000, "Real plot hover names the independently targeted dataset");
                tryCompare(tooltip, "opacity", 1, 2500, "The actual tooltip finishes its entry transition before geometry and style observations");
                const caption = named("hover.name"), intensity = named("hover.intensity");
                compare(tooltip.color, chart.colors.mainContentBackgroundHalfTransparent, "The plotted readout shares the Pattern figure's translucent background");
                compare(tooltip.border.color, chart.colors.chartGridLine, "The plotted readout shares the Pattern figure's border colour");
                compare(intensity.color, chart.colors.themeForeground, "The intensity line uses the common figure text colour");
                compare(intensity.font.family, Style.Fonts.fontFamily, "The intensity line uses the application's shared text font");
                verify(caption.segments.some(piece => piece.icon === "ed:experiment"), "The first hover line retains the experiment icon beside its name");
                const expected = mainScanColours()[pose.row];
                compare(String(caption.textColor).toLowerCase(), expected, "The hovered dataset name retains its independently recorded colour");
                verify(intensity.visible && Math.abs(parseFloat(intensity.text.replace(/^meas:\s*/, "").replace(/,/g, "")) - 255 * share) <= 1, "The second hover line draws the independent triangular input intensity within one count of pointer quantization");
                const background = tooltip;
                verify(Ui.rendered(background) && background.opacity > 0, "The actual plot readout background is visibly rendered");
                const texts = Render.texts(tooltip);
                verify(texts.some(item => item.text === chart.scan.rowText(pose.row)) && texts.some(item => item === intensity), "Both dataset and intensity lines have real rendered text");
                const box = background.mapToItem(layer, 0, 0, background.width, background.height);
                verify(box.x >= -1 && box.y >= -1 && box.x + box.width <= layer.width + 1 && box.y + box.height <= layer.height + 1, "The complete visible plot tooltip remains inside the plot, including edge hovers");
                const dx = Math.max(box.x - x, 0, x - box.x - box.width), dy = Math.max(box.y - y, 0, y - box.y - box.height);
                verify(Math.hypot(dx, dy) <= 2 * Style.Sizes.fontPixelSize, "The plot tooltip is next to the actual pointer rather than pinned elsewhere in the chart");
                for (const control of controls(chart).filter(item => String(item.objectName).includes("toolbar."))) {
                    const rect = control.mapToItem(layer, 0, 0, control.width, control.height);
                    verify(box.x + box.width <= rect.x || rect.x + rect.width <= box.x || box.y + box.height <= rect.y || rect.y + rect.height <= box.y, "The visible hover tooltip never overlaps an actual toolbar control");
                }
            }
        }
        function combo(item) {
            return typeof item.currentIndex === "number" && typeof item.currentText === "string" && item.model !== undefined;
        }
        function controls(root) {
            return Render.descendants(root).filter(item => item.visible && item.width > 0 && item.height > 0 && typeof item.toolTip === "string" && (combo(item) || (typeof item.checked === "boolean" && typeof item.fontIcon === "string")));
        }
        function pageBody(name) {
            return name === "home" ? Ui.page(app) : Render.descendants(app.contentItem).find(item => item.pageName === name);
        }
        function pageReady(name) {
            const selected = Ui.control(Probe, app, "appBar.tab." + name), page = Ui.page(app);
            return selected !== null && selected.checked && page !== null && Math.abs(page.mapToItem(app.contentItem, 0, 0).x) < 1;
        }
        function test_toolbar_data() {
            let rows = [];
            for (const page of ["experiment", "analysis"])
                for (const mode of ["pattern", "stacked", "map"])
                    for (const width of [1200, 740, 420])
                        rows.push({
                            tag: page + "-" + mode + "-" + width,
                            page: page,
                            mode: mode,
                            width: width
                        });
            return rows;
        }
        function test_toolbar(data) {
            open("stacked");
            chart.destroy();
            chart = null;
            const win = window();
            Ui.click(test, Probe, win, "appBar.tab." + data.page);
            tryVerify(() => pageBody(data.page) && pageBody(data.page).current && !Ui.moving(win.contentItem), 3000, "The toolbar witness reaches the actual settled chart page");
            const body = pageBody(data.page), title = data.mode[0].toUpperCase() + data.mode.slice(1);
            const tab = Array.from(body.mainTabs).find(item => item.text === title);
            verify(tab !== undefined && tab.enabled, "Every chart page offers the required " + title + " view");
            Ui.click(test, Probe, win, tab.objectName);
            tryCompare(tab, "checked", true, 1000, "Real tab input exposes the production toolbar");
            tryVerify(() => !Ui.moving(win.contentItem), 2000, "The chart tab finishes moving before toolbar observation");
            const targetName = data.mode === "pattern" ? "chart" : "scanView." + data.mode;
            chart = Render.descendants(body).find(item => item.objectName === targetName && item.visible && item.shown);
            verify(chart !== undefined && chart !== null, "Toolbar acceptance observes the actual page's live chart instance");
            // A wide application must leave the chart wide after its adaptive sidebar.
            const minimum = win.minimumWidth, wide = Math.max(2000, minimum + 1000);
            const requested = data.width === 420 ? minimum : data.width === 740 ? 740 : wide;
            win.width = requested;
            win.height = Math.max(win.minimumHeight, 900);
            tryVerify(() => Math.abs(win.width - requested) <= 1, 2000, "Toolbar geometry uses the actual supported minimum, middle or wide application width");
            tryVerify(() => pageReady(data.page), 3000, "The actual chart page reaches its viewport after application resize");
            settled(chart);
            const toolbar = findChild(chart, targetName + ".toolbar");
            verify(toolbar !== null, "The active chart owns its actual control row");
            let selector = null, previous = "", stable = 0;
            tryVerify(() => {
                selector = Ui.find(body, "mainArea.blockSelectorRow");
                if (!selector || toolbar.units.length === 0)
                    return false;
                const items = toolbar.units.map(unit => unit.item);
                const geometry = [selector, chart, toolbar].concat(items).map(item => {
                    const point = item.mapToItem(win.contentItem, 0, 0);
                    return [point.x, point.y, item.width, item.height].map(value => Math.round(value * 10) / 10);
                });
                const current = JSON.stringify(geometry);
                stable = current === previous ? stable + 1 : 0;
                previous = current;
                return stable >= 3;
            }, 4000, "The full block selector and actual toolbar finish moving after the resize");
            const items = toolbar.units.map(unit => unit.item).filter(item => item.visible);
            verify(items.length >= 6, "Toolbar acceptance observes the chart's selectors and actions");
            const overflow = Array.from(toolbar.overflow);
            const more = findChild(toolbar, toolbar.objectName + ".more");
            verify(more !== null, "The live toolbar owns its More action");
            compare(more.visible, overflow.length > 0, "More is shown exactly when the controls leave the row");
            const shown = items.filter(item => !overflow.includes(item));
            if (more.visible)
                shown.push(more);
            const handles = shown.map(item => {
                const point = item.mapToItem(chart, 0, 0);
                verify(Ui.exposed(item) && point.x >= 0 && point.x + item.width <= chart.width + 1,
                       "Every control left in the row is exposed and wholly inside the chart: " + item.objectName);
                return { left: point.x, right: point.x + item.width, y: Math.round(point.y) };
            });
            compare(new Set(handles.map(item => item.y)).size, 1, "ADR-0090 places the shown controls on one line");
            const left = Math.min(...handles.map(item => item.left)), right = Math.max(...handles.map(item => item.right));
            const selectorBox = selector.mapToItem(chart, 0, 0, selector.width, selector.height);
            verify(selectorBox.y + selectorBox.height <= handles[0].y + 1,
                   "The block selector has its own row above the chart controls at every width");
            if (data.width === 1200)
                verify(overflow.every(item => item.toolbarInMore === true), "The wide view has room for every control configured for the row");
            if (overflow.length > 0) {
                verify(overflow.every(item => !Ui.exposed(item)), "Overflow controls leave the chart row completely");
                Ui.click(test, Probe, win, more.objectName, true);
                const popup = findChild(toolbar, more.objectName + ".popup");
                verify(popup !== null, "The actual More input owns the chart's popup");
                tryCompare(popup, "opened", true, 2000, "The toolbar's More popup opens by pointer input");
                for (const original of overflow) {
                    const entry = findChild(popup.contentItem, original.objectName + ".overflow");
                    verify(entry !== null && Ui.exposed(entry), "The open popup exposes the displaced control: " + original.objectName);
                    compare(entry.enabled, original.enabled, "An overflow copy has its control's enabled state");
                }
                const legend = overflow.find(item => item.objectName === targetName + ".toolbar.legend");
                if (data.mode === "pattern" && data.width === 420)
                    verify(legend !== undefined, "The narrowest pattern has its legend button in More");
                // Pressed twice, so that the legend is left as it was.
                for (let press = 0; legend && press < 2; ++press) {
                    const before = legend.checked, copy = findChild(popup.contentItem, legend.objectName + ".overflow");
                    mouseClick(copy);
                    tryCompare(legend, "checked", !before, 1000, "A click on the legend's copy in More switches the legend");
                    tryCompare(copy, "checked", !before, 1000, "The copy in More shows the legend's new state");
                }
                popup.close();
                tryCompare(popup, "visible", false, 2000, "The toolbar popup releases the chart before the next case");
            }
            // ADR-0017: the selector row ends one em from the main area's right edge, and the toolbar is centred under it.
            verify(selectorBox.width > 0 && Math.abs((left + right) / 2 - (selectorBox.x + selectorBox.width / 2)) <= 1,
                   "The independent toolbar row is centred under the block selector's row: " + JSON.stringify({left, right, selector: [selectorBox.x, selectorBox.width], width: chart.width}));
        }
        Component {
            id: delayedViewportWidth
            Binding {
                required property Item viewport
                required property real heldWidth
                target: viewport
                property: "anchors.rightMargin"
                value: viewport.parent.width - heldWidth
            }
        }
        function test_selected_main_pane_survives_resize_data() {
            return [
                {tag: "pattern-jump", tab: "pattern", pane: "chart", step: 0},
                {tag: "pattern-steps", tab: "pattern", pane: "chart", step: 60},
                {tag: "last-tab-jump", tab: "evolution", pane: "evolution", step: 0},
                {tag: "last-tab-steps", tab: "evolution", pane: "evolution", step: 60},
                {tag: "late-layout-pattern", tab: "pattern", pane: "chart", step: 0, lateLayout: true},
                {tag: "late-layout-last-tab", tab: "evolution", pane: "evolution", step: 0, lateLayout: true}
            ];
        }
        function paneCoversViewport(pane, viewport) {
            if (!pane || viewport.width <= 0 || viewport.height <= 0)
                return false;
            for (let item = pane; item && item !== viewport; item = item.parent) {
                if (!item.visible || item.opacity < 0.99)
                    return false;
                const origin = item.mapToItem(viewport, 0, 0);
                if ((item === pane || item.clip) && (origin.x > 1 || origin.x + item.width < viewport.width - 1 ||
                        origin.y > viewport.height / 2 || origin.y + item.height < viewport.height / 2))
                    return false;
            }
            return true;
        }
        function test_selected_main_pane_survives_resize(data) {
            open("stacked");
            Preferences.sideBarBeside = true;
            Preferences.sideBarInstead = false;
            chart.destroy();
            chart = null;

            const win = window();
            win.width = 1800;
            win.height = 900;
            Ui.click(test, Probe, win, "appBar.tab.analysis");
            tryVerify(() => pageBody("analysis") && pageBody("analysis").current, 3000,
                      "The actual Analysis page is ready for selecting a chart");
            const body = pageBody("analysis");
            const view = body.pageViewItem;
            verify(view && view.pagesView, "Analysis exposes its actual main-area viewport");
            const tabs = Array.from(view.tabs).filter(tab => tab.visible && tab.enabled);
            const tab = tabs.find(item => item.objectName === "mainArea.tab." + data.tab);
            verify(tab, "The committed scan offers the requested Analysis tab");
            if (data.tab === "evolution")
                compare(tab, tabs[tabs.length - 1], "Evolution is the last available Analysis tab");
            if (!tab.checked)
                Ui.click(test, Probe, win, tab.objectName);
            tryCompare(tab, "checked", true, 2000, "A pointer selects the requested chart before resize");

            const viewport = view.pagesView;
            const expected = findChild(view, data.pane);
            const structure = findChild(view, "structure.view");
            verify(expected && structure, "Analysis has both the selected chart and the competing Structure pane");
            tryVerify(() => paneCoversViewport(expected, viewport), 2500,
                      "The selected chart fills the main viewport before resizing");

            const wide = win.width;
            const narrow = 360;
            verify(wide > narrow, "The wide witness has room for a sidebar beside the chart");
            Ui.waitForWorkflowPage(test, win);
            tryVerify(() => body.sidesTogether && Ui.exposed(body.displayedSidebarItem)
                && body.displayedSidebarItem.width < wide, 2500,
                "The settled wide window exposes its actual sidebar beside the chart");

            const observations = [];
            for (const end of [narrow, wide]) {
                const before = viewport.width;
                // Delay only the inner layout. The selected tab and the viewport's scroll state
                // remain under the control of the production MainView throughout the resize.
                const delayed = data.lateLayout ? delayedViewportWidth.createObject(view, {
                    viewport: viewport, heldWidth: before
                }) : null;
                verify(!data.lateLayout || delayed, "The late-layout witness holds only the nested viewport width");
                if (data.step) {
                    const direction = end > win.width ? 1 : -1;
                    const start = win.width;
                    for (let width = start + direction * data.step;
                         direction * (end - width) > 0; width += direction * data.step) {
                        win.width = width;
                        wait(16);
                    }
                }
                win.width = end;
                tryCompare(win, "width", end, 2000, "The native window reaches the requested width");
                const compact = end === narrow;
                tryVerify(() => AppSizes.oneSide === compact && body.sidesTogether === !compact
                    && Ui.exposed(body.displayedSidebarItem) === !compact, 2500,
                    "ADR-0103 W7 keeps the chart alone at the compact width and exposes its sidebar again when wide");
                if (delayed) {
                    tryVerify(() => Math.abs(view.width - before) > 1, 2000,
                              "The outer view accepts the resize before its delayed viewport");
                    win.update();
                    verify(waitForRendering(win.contentItem), "The outer resize has a frame before the inner layout catches up");
                    compare(viewport.width, before, "The inner viewport kept its old width through that frame");
                    delayed.when = false;
                    delayed.destroy();
                    tryVerify(() => Math.abs(viewport.width - view.width) < 1, 2000,
                              "The delayed viewport adopts its final width without changing the tab");
                }
                // Let the resize and any in-flight tab transition finish before judging the pane.
                wait(500);
                verify(waitForPolish(win.contentItem), "The resized workflow window completes its layout");
                win.update();
                verify(waitForRendering(win.contentItem), "The resized workflow window presents a completed frame");
                observations.push({
                    width: win.width, selected: tab.checked,
                    viewportWidth: viewport.width, chartLeft: expected.mapToItem(viewport, 0, 0).x,
                    chart: paneCoversViewport(expected, viewport),
                    structure: paneCoversViewport(structure, viewport)
                });
            }
            verify(observations.every(frame => frame.selected && frame.chart && !frame.structure),
                   "The selected chart fills the main viewport after narrowing and widening: " + JSON.stringify(observations));
        }
        function test_cache_and_pacing_data() {
            return ["stacked", "map"].map(mode => ({
                        tag: mode,
                        mode: mode
                    }));
        }
        function test_cache_and_pacing(data) {
            open(data.mode);
            const layer = named("layer");
            verify(typeof layer.traceBuildCount === "number" && typeof layer.redrawCount === "number", "The real renderer exposes trace-work and rendered-update observations");
            const traces = layer.traceBuildCount;
            chart.width += 37;
            settled(chart);
            verify(layer.traceBuildCount > traces, "Changing the plot width positively invalidates the real reduced trace cache");
            const cached = layer.traceBuildCount, draws = layer.redrawCount, startFrames = frames;
            for (let i = 0; i < 31; ++i) {
                if (data.mode === "map")
                    Session.project.mapDirection = Session.project.mapDirection === "normal" ? "inverted" : "normal";
                else
                    Preferences.colourScheme = Preferences.colourScheme === "main" ? "colourBlindSafe" : "main";
                Preferences.chartHighlightSelected = !Preferences.chartHighlightSelected;
                Session.project.currentExperimentIndex = i % 3;
                if (data.mode === "stacked") {
                    const spacing = named("toolbar.spacing");
                    spacing.activated(i % 5);
                }
            }
            settled(chart);
            compare(layer.traceBuildCount, cached, "Colour reversal and highlight never recompute a reduced trace");
            verify(layer.redrawCount > draws, "A changed style actually redraws the renderer");
            verify(layer.redrawCount - draws <= frames - startFrames, "Many synchronous changes redraw at most once per observed frame");
        }
        function test_pages_at_minimum_data() {
            return ["home", "project", "structure", "experiment", "analysis", "report"].map((page, index) => ({
                        tag: page,
                        page: page,
                        index: index
                    }));
        }
        function test_pages_at_minimum(data) {
            open("stacked");
            chart.destroy();
            chart = null;
            const win = window();
            setCompactMinimum(win);
            Ui.click(test, Probe, win, "appBar.tab." + data.page);
            tryVerify(() => pageBody(data.page) && pageReady(data.page), 3000, "The minimum-size witness reaches the actual selected page including Home");
            Ui.waitForWorkflowPage(test, win);
            if (data.index > 0) {
                const toggle = Ui.control(Probe, win, "appBar.button.sideBar");
                verify(toggle && toggle.enabled, "Every loaded page offers its sidebar at the supported minimum");
                if (!toggle.checked)
                    Ui.click(test, Probe, win, toggle.objectName);
                tryVerify(() => toggle.checked && !Ui.moving(win.contentItem), 2500,
                    "The real compact sidebar is open before inspecting its inputs");
            }
            verify(waitForPolish(win.contentItem) && waitForRendering(win.contentItem), "Every page at exactly the minimum has a completed frame");
            if (data.index > 0) {
                const sidebar = findChild(pageBody(data.page), "workflow." + data.page + ".sidebarHost");
                // It slides in from the side: its place counts as well as its width.
                tryVerify(() => sidebar && Ui.exposed(sidebar) && Math.abs(sidebar.width - win.width) <= 1
                          && Math.abs(sidebar.mapToItem(win.contentItem, 0, 0).x) <= 1, 2000,
                          "The selected sidebar is usable across the whole minimum-width page");
            }
            const current = pageBody(data.page), image = grabImage(win.contentItem);
            verify(current !== undefined && current !== null && pageReady(data.page) && image.width > 0, "Every real page produces a minimum-size capture");
            const fields = Render.descendants(current).filter(item => item.visible && item.width > 0 && item.height > 0 && (combo(item) || (typeof item.cursorPosition === "number" && typeof item.readOnly === "boolean") || item.objectName.startsWith("group.")) && Ui.inPane(item));
            if (data.index > 0)
                verify(fields.length > 0, "Loaded workflow pages retain reachable real inputs at the minimum");
            for (const field of fields) {
                const folded = [];
                for (let parent = field.parent; parent; parent = parent.parent)
                    if (parent.titleArea && parent.collapsible && parent.collapsed)
                        folded.push(parent);
                for (const group of folded.reverse()) {
                    Ui.scrollIntoView(group.titleArea);
                    const hit = Ui.clickPoint(group.titleArea);
                    verify(hit !== null, "Every folded ancestor has a reachable header at the supported minimum");
                    mouseClick(group.titleArea, hit.x, hit.y);
                    tryCompare(group, "collapsed", false, 1500, "Real header input reveals the minimum-size control before scrolling to it");
                }
                Ui.scrollIntoView(field);
                const at = field.mapToItem(win.contentItem, 0, 0);
                verify(at.x >= -1 && at.x + field.width <= win.width + 1, "No actual input field or whole group is clipped horizontally at the minimum");
                verify(waitForPolish(win.contentItem), "Minimum-size input scrolling completes its actual layout");
                tryVerify(() => Ui.exposed(field), 1000, "Vertical scrolling reaches each actual input at the minimum: " + field.objectName);
            }
        }
        function window() {
            app = appFactory.createObject(null);
            verify(app !== null, "Minimum-size acceptance uses the production Main window");
            app.width = 1280;
            app.height = 768;
            app.requestActivate();
            tryCompare(app, "active", true, 2000, "The actual application window receives native pointer input");
            verify(waitForRendering(app.contentItem), "The production application completes its initial frame");
            return app;
        }
        function test_desktop_minimum() {
            const win = window();
            tryCompare(win, "minimumHeight", 600, 2000, "ADR-0103 sets the minimum height to 600 logical pixels with the sidebar at the side");
            setCompactMinimum(win);
        }
        function setCompactMinimum(win) {
            compare(AppSizes.minimumAppWidth, 360, "ADR-0103 sets the supported width to 360 logical pixels");
            compare(win.minimumWidth, 360, "The native window publishes that minimum width to its window manager");
            win.width = 360;
            tryCompare(win, "minimumHeight", 600, 2000, "ADR-0103 sets the minimum height to 600 logical pixels with the sidebar below");
            win.height = win.minimumHeight;
            verify(waitForPolish(win.contentItem) && waitForRendering(win.contentItem), "The compact layout renders at the published native minimum");
            verify(win.width >= win.appBarCentralTabs.width && win.height > 2 * AppSizes.toolbarControlSize, "The published native minimum leaves room for the workflow controls");
        }
        function test_four_stacked_banks_fit_the_low_window_data() {
            return [
                {tag: "wide-control", width: 1280, height: 800},
                {tag: "low", width: 800, height: 600}
            ];
        }
        function test_four_stacked_banks_fit_the_low_window(data) {
            // live_examples: the published Ho WISH project's bank order is part of the stacked witness.
            const location = SettingsProof.copyProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-tof_ho2bacuo5-wish/project"));
            verify(Session.openProject(location), "The published Ho WISH project opens with its four measured banks");
            const banks = ["wish_5_6", "wish_4_7", "wish_3_8", "wish_2_9"];
            const win = window();
            win.width = data.width;
            win.height = data.height;
            tryCompare(win, "height", data.height, 2000, "The native window actually reaches the requested height");
            verify(waitForPolish(win.contentItem) && waitForRendering(win.contentItem),
                   "The requested WISH viewport is actually rendered");
            const cover = findChild(win, "app.tooSmall");
            tryVerify(() => cover && !cover.visible, 2000, "The requested height leaves the workflow visible");
            Ui.click(test, Probe, win, "appBar.tab.analysis");
            tryVerify(() => pageReady("analysis"), 3000, "The WISH witness reaches the real Analysis page");
            Ui.click(test, Probe, win, "mainArea.tab.stacked");
            tryVerify(() => {
                chart = Render.descendants(pageBody("analysis")).find(item =>
                    item.objectName === "scanView.stacked" && item.shown && Ui.exposed(item));
                return chart && chart.scan && chart.scan.joint && chart.scan.count === banks.length && chart.scan.loaded === banks.length;
            }, 5000, "The actual Stacked plot loads all four distinct measured banks in the joint project");
            settled(chart);
            const axes = named("axes");
            const layer = named("layer");
            tryVerify(() => banks.every((name, index) => {
                const label = findChild(chart, "scanView.stacked.rowLabel." + index);
                return Ui.exposed(label) && chart.scan.rowText(index) === name &&
                    layer.rowOf(index) >= axes.axisY.min && layer.peakOf(index) <= axes.axisY.max;
            }), 3000, "The named WISH banks all have drawn labels and fit from baseline to peak");
        }

        function test_placeholder_boundary_and_state() {
            Preferences.sideBarInstead = false;
            open("stacked");
            chart.destroy();
            chart = null;
            const win = window();
            setCompactMinimum(win);
            const w = win.minimumWidth, h = win.minimumHeight;
            Ui.click(test, Probe, win, "appBar.tab.analysis");
            tryVerify(() => pageReady("analysis") && !Ui.moving(win.contentItem), 3000, "The restored-state witness starts on a settled nondefault page");
            Session.project.currentExperimentIndex = 1;
            const retainedPage = pageBody("analysis");
            const tabs = Array.from(retainedPage.mainTabs || []);
            const stacked = tabs.find(tab => tab.text === "Stacked");
            verify(stacked !== undefined, "The loaded scan offers a real Stacked tab for resize restoration");
            Ui.click(test, Probe, win, stacked.objectName);
            const viewports = Render.descendants(retainedPage).filter(item => typeof item.contentY === "number" && item.contentHeight > item.height);
            for (const viewport of viewports)
                viewport.contentY = Math.min(53, viewport.contentHeight - viewport.height);
            const scrolls = viewports.map(item => item.contentY);
            verify(w >= win.appBarCentralTabs.width && h > 2 * AppSizes.toolbarControlSize, "The undersize predicate shares a usable desktop minimum");
            const reference = emptyFactory.createObject(surface);
            const project = Session.project, page = Globals.Vars.appBarCurrentIndex;
            const cover = findChild(win, "app.tooSmall"), label = findChild(win, "app.tooSmall.text"), root = Ui.windowRoot(win);
            verify(cover !== null && label !== null, "The actual Main window owns the named undersize overlay and its empty-view label");
            compare(cover.parent, win.Overlay.overlay, "The undersize cover belongs to the complete window overlay rather than the application content subtree");
            verify(label.parent === cover && String(label.text) === "Increase the window size", "The named overlay contains the exact requested increase-window message");
            const home = Ui.control(Probe, win, "appBar.tab.home");
            verify(home !== null && home.enabled && !home.checked, "The pointer-blocking witness targets a real enabled nonselected navigation control");
            win.minimumWidth = 0;
            win.minimumHeight = 0;
            for (const size of [[w - 1, h], [w, h - 1], [w - 1, h - 1], [w, h], [w + 1, h + 1]]) {
                win.width = size[0];
                win.height = size[1];
                tryCompare(win, "width", size[0], 1500, "The native boundary witness actually reaches its requested browser-sized width");
                tryCompare(win, "height", size[1], 1500, "The native boundary witness actually reaches its requested browser-sized height");
                verify(waitForPolish(root) && waitForRendering(root), "A resize reaches its completed full-window overlay layout");
                const small = size[0] < w || size[1] < h;
                tryCompare(cover, "visible", small, 1500, "The named placeholder appears below either threshold and disappears exactly at the minimum");
                compare(label.visible, small, "The actual empty-view label follows the overlay's effective visibility");
                if (small) {
                    const box = cover.mapToItem(root, 0, 0, cover.width, cover.height);
                    verify(Math.abs(box.x) <= 1 && Math.abs(box.y) <= 1 && Math.abs(box.width - win.width) <= 1 && Math.abs(box.height - win.height) <= 1, "The named overlay covers the entire application area including app and status bars");
                    const at = label.mapToItem(root, label.width / 2, label.height / 2);
                    compare(label.font.family, reference.font.family, "The placeholder reuses the empty-view font family");
                    compare(label.font.pixelSize, reference.font.pixelSize, "The placeholder reuses the empty-view font size");
                    compare(label.font.weight, reference.font.weight, "The placeholder reuses the empty-view font weight");
                    compare(label.color, reference.color, "The placeholder reuses the empty-view disabled text colour");
                    verify(Math.abs(at.x - win.width / 2) <= 1 && Math.abs(at.y - win.height / 2) <= 1, "The undersize message is centred in the complete application area");
                    const image = grabImage(root), expected = Style.Colors.contentBackground;
                    const text = label.mapToItem(root, 0, 0, label.width, label.height);
                    const dpr = image.width / root.width;
                    const empty = colour => ["r", "g", "b"].every(channel => Math.abs(colour[channel] - expected[channel]) <= 1 / 255);
                    for (let y = 3; y < root.height; y += 29)
                        for (let x = 3; x < root.width; x += 31)
                            if (x < text.x - 3 || x > text.x + text.width + 3 || y < text.y - 3 || y > text.y + text.height + 3)
                                verify(empty(image.pixel(Math.floor(x * dpr), Math.floor(y * dpr))), "The complete undersize frame paints only the empty-view background outside its message");
                    let ink = false;
                    for (let y = Math.max(0, Math.floor(text.y * dpr)); y < Math.min(image.height, (text.y + text.height) * dpr) && !ink; y += 2)
                        for (let x = Math.max(0, Math.floor(text.x * dpr)); x < Math.min(image.width, (text.x + text.width) * dpr) && !ink; x += 2)
                            ink = !empty(image.pixel(x, y));
                    verify(ink, "The named increase-window message contributes actual visible glyph ink");
                    const hit = Ui.clickPoint(home);
                    verify(hit !== null, "The underlying enabled navigation target remains in the window for pointer interception");
                    mouseClick(home, hit.x, hit.y);
                    compare(Globals.Vars.appBarCurrentIndex, page, "The undersize overlay blocks actual pointer activation of a covered application control");
                }
            }
            compare(Session.project, project, "Resizing across the minimum preserves the current project instance");
            compare(Globals.Vars.appBarCurrentIndex, page, "Resizing across the minimum preserves navigation state");
            compare(pageBody("analysis"), retainedPage, "Resize restoration retains the original page object rather than recreating it");
            compare(Session.project.currentExperimentIndex, 1, "Resize restoration retains the selected dataset");
            verify(stacked.checked, "Resize restoration retains the selected chart tab");
            for (let index = 0; index < viewports.length; ++index)
                compare(viewports[index].contentY, scrolls[index], "Resize restoration retains each existing scroll position");
            Ui.click(test, Probe, win, "appBar.tab.home");
            tryCompare(home, "checked", true, 1500, "The same real navigation control accepts pointer input after the overlay disappears");
            reference.destroy();
        }
    }
}
