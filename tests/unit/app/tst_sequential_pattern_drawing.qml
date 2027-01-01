// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Window
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import "SequentialDrawing.js" as Drawing

Item {
    id: surface
    width: 1400
    height: 1000
    Component {
        id: factory
        Main {
            width: 1400
            height: 1000
            visible: true
        }
    }
    TestCase {
        id: test
        name: "SequentialPatternDrawing"
        when: windowShown
        property var appWindow
        property var chart
        property url projectRoot
        readonly property string fixture: "tests/fixtures/scan_template/project"
        readonly property var files: ["all594687.dat", "all594791.dat", "all594842.dat"]
        property var inputs
        property var measuredLine: null
        property var calculatedLine: null
        property int seriesRevision: 0
        // The frames the window painted, and when it painted the last one. A picture taken here is not counted.
        property int paintedFrames: 0
        property double paintedAt: 0

        Connections {
            target: test.appWindow
            function onFrameSwapped() {
                ++test.paintedFrames;
                test.paintedAt = Date.now();
            }
        }
        Connections {
            target: test.measuredLine
            function onPointsReplaced() { ++test.seriesRevision; }
        }
        Connections {
            target: test.calculatedLine
            function onPointsReplaced() { ++test.seriesRevision; }
        }

        property var captures: []
        property var initialPoints: []
        property string captureKind: ""

        property var savedMeasuredStyle
        property bool savedFitResults
        function init() {
            savedFitResults = Preferences.showFitResults;
            savedMeasuredStyle = typeof Preferences.patternMeasuredStyle === "string" ? Preferences.patternMeasuredStyle : null;
            if (savedMeasuredStyle !== null)
                Preferences.patternMeasuredStyle = "linePoints";
        }
        function cleanup() {
            SettingsProof.releaseScanStop();
            Preferences.showFitResults = savedFitResults;
            if (savedMeasuredStyle !== null)
                Preferences.patternMeasuredStyle = savedMeasuredStyle;
            if (Session.project && Session.project.fit.running) {
                Session.project.fit.cancel();
                tryVerify(() => !Session.project.fit.running, 10000, "The real scan worker must stop before the chart is destroyed");
            }
            const cleared = SettingsProof.clearScanStop();
            Session.closeProject();
            if (appWindow) {
                appWindow.close();
                appWindow.destroy();
            }
            appWindow = null;
            chart = null;
            measuredLine = null;
            calculatedLine = null;
            inputs = null;
            captures = [];
            initialPoints = [];
            verify(cleared, "Clear the test-owned file hold before closing the project");
        }
        function setupScan() {
            AppState.reset();
            appWindow = factory.createObject(null);
            verify(appWindow !== null, "Sequential drawing uses the actual Main window");
            appWindow.requestActivate();
            tryCompare(appWindow, "active", true, 2000, "The real scan window must receive pointer input");
            if (captureKind === "fills") {
                // A restored or initially clamped window can leave too few
                // interior pixels. Size the real window after it is shown.
                appWindow.minimumWidth = surface.width;
                appWindow.minimumHeight = surface.height;
                appWindow.width = surface.width;
                appWindow.height = surface.height;
                tryVerify(() => appWindow.width >= surface.width && appWindow.height >= surface.height,
                          2000, "The fill witness needs the full logical raster");
            }
            projectRoot = SettingsProof.copyProject(Probe.repoUrl(fixture));
            verify(String(projectRoot) !== "", "The saved three-file scan must be copied before fitting");
            inputs = files.map(prepareInput);
            verify(Session.openProject(projectRoot), "The sequential drawing witness must open the saved independent scan");
            tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project), 10000, "The scan must finish loading its initial pattern");
            verify(Session.project.scan && Session.project.fit.scanTotal === 3, "The real worker must retain all three saved measured files");
            Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
            const page = Ui.page(appWindow);
            tryVerify(() => !Ui.moving(appWindow.contentItem), 2000, "The Analysis page must settle before scan input");
            chart = Render.descendants(page).find(item => item.objectName === "chart" && item.visible && item.shown && item.report === null);
            verify(chart !== undefined && chart.Window.window === appWindow, "The scan must draw in its actual visible app-owned chart");
            measuredLine = findChild(chart, "chart.series.meas");
            calculatedLine = findChild(chart, "chart.series.calc");
            verify(measuredLine && calculatedLine, "The visible chart exposes both actual series");
            const toggle = Render.descendants(chart).find(item => item.toolTip === "Show each structure's curve" && typeof item.checked === "boolean");
            verify(toggle !== undefined && toggle.visible, "The real chart must expose the structure-curve toolbar toggle");
            if (!toggle.checked) {
                appWindow.update();
                verify(waitForRendering(appWindow.contentItem), "The actual structure toggle must render before input");
                const at = Ui.clickPoint(toggle);
                verify(at !== null, "The structure toggle must be exposed to real pointer input");
                mouseClick(toggle, at.x, at.y);
            }
            tryCompare(toggle, "checked", true, 1000, "The structure fills must be switched on through the real toolbar");
            // The fit writes the calculated curve under the input's name in a
            // separate path. Its CSV identifies the plotted result without a UI file label.
            const scan = Session.project.analysis.sequentialFit;
            scan.savePatterns = true;
            compare(scan.savePatterns, true, "The fit must save each dataset's calculated CSV");
            Session.project.fit.patternUpdates = 0;
            compare(Session.project.fit.patternUpdates, 0, "Every-pattern mode must exercise each real scan handover");
            appWindow.update();
            verify(waitForRendering(appWindow.contentItem), "The initial pattern must reach a real rendered frame");
        }
        function seriesPoints(series) {
            const result = [];
            for (let i = 0; i < series.count; ++i)
                result.push({
                    x: series.at(i).x,
                    y: series.at(i).y
                });
            return result;
        }
        function prepareInput(file, index) {
            const path = "experiments/d20_scan/" + file;
            const measured = new Map();
            const rows = Probe.readFile(fixture + "/" + path).split("\n").map(row => {
                const cells = row.trim().split(/\s+/).map(Number);
                if (cells.length !== 3 || !cells.every(Number.isFinite))
                    return row;
                const x = Math.round(cells[0] * 10000) / 10000;
                // Give each real input a distinct baseline in the low-angle
                // band. The fitted background is free to follow this offset.
                const y = Number((cells[1] + index * 400).toFixed(3));
                measured.set(x, y);
                return `   ${x.toFixed(4)}          ${y.toFixed(3)}      ${cells[2].toFixed(3)}`;
            });
            verify(SettingsProof.write(projectRoot, path, rows.join("\n")), "Write the marked measured source " + file);
            // d20.edi excludes 0–8 and 150–180 degrees. The measured series
            // shows those samples, but the fitted calculated grid omits them.
            const grid = [...measured.keys()].filter(x => x > 8 && x < 150);
            verify(grid.length > 0, "The input supplies its independent calculated grid " + file);
            const band = bandMean([...measured].map(([x, y]) => ({x, y})));
            return {file, measured, grid, band};
        }
        function bandMean(points) {
            const band = points.filter(point => point.x >= 10 && point.x <= 14);
            compare(band.length, 40, "The 10–14 degree baseline anchor must cover its complete band");
            return band.reduce((total, point) => total + point.y, 0) / band.length;
        }
        function anchoredInput(points) {
            const mean = bandMean(points);
            // Less than half the separation of the authored backgrounds.
            const matches = inputs.filter(input => Math.abs(input.band - mean) <= 100);
            compare(matches.length, 1, "The candidate's calculated baseline must identify exactly one original input: " + mean);
            return matches[0];
        }
        function savedCalculation(file) {
            const csv = SettingsProof.text(projectRoot, "analysis/patterns/" + file.replace(/\.dat$/, ".csv"));
            const rows = csv.trim().split(/\r?\n/);
            const headers = rows.shift().split(",");
            const axis = headers.indexOf("two_theta"), calculated = headers.indexOf("intensity_calc");
            verify(axis >= 0 && calculated >= 0, "The fit's named CSV supplies position and calculated intensity: " + file);
            const points = new Map();
            for (const row of rows) {
                const cells = row.split(",");
                const text = cells[calculated];
                if (!text || !cells[axis] || !Number.isFinite(Number(text)) || !Number.isFinite(Number(cells[axis])))
                    continue;
                // The exported calculated intensities are rounded to the measured precision.
                const digits = text.indexOf(".") < 0 ? 0 : text.length - text.indexOf(".") - 1;
                const y = Number(text);
                points.set(Number(cells[axis]), {y, tolerance: 0.5 * Math.pow(10, -digits) + Math.abs(y) * Number.EPSILON * 4});
            }
            verify(points.size > 0, "The fit's named CSV contains a calculated curve: " + file);
            return points;
        }
        function measuredErrors(actual, input) {
            const wrong = actual.filter(point => !input.has(point.x) || input.get(point.x) !== point.y).length;
            return wrong + Math.abs(actual.length - input.size);
        }
        function observeSeries() {
            const points = seriesPoints(calculatedLine), measured = seriesPoints(measuredLine);
            return {points, measured, signature: JSON.stringify(points), measuredSignature: JSON.stringify(measured)};
        }
        function receipt(frame) {
            const result = {};
            for (const key in frame)
                result[key] = key === "signature" ? "observed, not a scientific golden"
                    : key === "pixels" ? "captured frame"
                    : key === "measured" ? frame.measured.length : frame[key];
            return result;
        }
        function plotBox(graph, image) {
            const xAxis = findChild(chart, "chart.axis.x"), yAxis = findChild(chart, "chart.axis.y");
            const at = graph.mapToItem(appWindow.contentItem, graph.plotArea.x, graph.plotArea.y);
            const ratio = image.width / appWindow.contentItem.width;
            verify(image.width > 0 && image.height > 0 && graph.plotArea.width > 0 && xAxis.max > xAxis.min && yAxis.max > yAxis.min, "The renderer must expose a real nonempty image and finite plot geometry");
            return {
                x: at.x * ratio,
                y: at.y * ratio,
                width: graph.plotArea.width * ratio,
                height: graph.plotArea.height * ratio,
                left: xAxis.min,
                right: xAxis.max,
                bottom: yAxis.min,
                top: yAxis.max,
                ratio: ratio
            };
        }
        function structureAreas(graph) {
            return graph.seriesList.filter(series => String(series.objectName).startsWith("chart.series.structure.") &&
                series.visible && series.opacity > 0 && series.color.a > 0 &&
                series.upperSeries && series.upperSeries.count > 0 &&
                series.lowerSeries && series.lowerSeries.count > 0);
        }
        function snapshot(series) {
            const fit = Session.project.fit, running = fit.running;
            const revision = seriesRevision;
            const graph = findChild(chart, "chart.view.main");
            verify(graph !== null && series.points.length > 0 && series.measured.length > 0,
                   "The real main graph contains both a calculated and a measured curve");
            const image = grabImage(appWindow.contentItem);
            const box = plotBox(graph, image);
            const live = graph.seriesList.filter(series => series.visible && series.opacity > 0 && series.color.a > 0);
            const calculated = live.filter(series => series.objectName === "chart.series.calc");
            const pixels = {
                image,
                box,
                points: series.points,
                colour: calculatedLine.color,
                initial: initialPoints,
                background: chart.colors.chartBackground
            };
            if (running !== fit.running)
                return null;
            if (revision !== seriesRevision) {
                const drawn = observeSeries();
                if (drawn.signature !== series.signature || drawn.measuredSignature !== series.measuredSignature)
                    return null;
            }
            const record = {
                file: "",
                running,
                fitted: fit.scanFitted,
                count: series.points.length,
                signature: series.signature,
                measured: series.measured,
                calculatedCount: calculated.length,
                structureAreaCount: structureAreas(graph).length,
                pixels
            };
            if (initialPoints.length === 0)
                initialPoints = series.points;
            return record;
        }
        function analyze(frame) {
            // Analyze immutable captures after the worker runs; pixel scans must not delay handovers.
            const p = frame.pixels;
            frame.calculation = Drawing.calculatedPixels(p.image, p.box, p.points, p.colour, p.initial, p.background);
            const stage = frame.running ? "running-" : "settled-";
            p.image.save("sequential-" + captureKind + "-" + stage + (frame.file || frame.picture || "initial") + ".png");
            console.info("SEQUENTIAL_FRAME", JSON.stringify(receipt(frame)));
            return frame;
        }
        // The first picture that shows the calculated curve. A view may gather its changes for at most 100 ms before it
        // draws them (edi ADR-0102, rule 4), so after a first picture the app is left alone for that time. A second
        // picture is taken only when the app painted a frame by itself meanwhile: nothing here asks for one. Both are
        // judged at the end, because judging takes longer than the limit, and an empty first picture is saved too.
        function firstCurve(kind) {
            const limit = 100, pictures = [];
            function take(ms) {
                const series = observeSeries();
                const frame = snapshot(series);
                if (frame === null)
                    return;
                frame.picture = "initial-" + (pictures.length + 1);
                frame.ms = ms;
                pictures.push({series, frame});
            }
            take(0);
            const started = Date.now(), before = paintedFrames;
            let painted = null;
            while (Date.now() - started < limit) {
                wait(1);
                if (paintedFrames > before && paintedAt - started <= limit)
                    painted = paintedAt - started;
            }
            if (painted !== null)
                take(painted);
            const shown = pictures.find(picture => analyze(picture.frame).calculation.pixels >= 40);
            console.info("SEQUENTIAL_FIRST_CURVE", JSON.stringify({
                kind,
                ms: shown ? shown.frame.ms : null,
                picture: shown ? pictures.indexOf(shown) + 1 : null,
                pictures: pictures.length,
                limit
            }));
            if (shown)
                initialPoints = shown.series.points;
            return shown || pictures[0] || null;
        }
        function captureFills(phase, file, held = null) {
            const project = Session.project;
            const running = phase === "running";
            const graph = findChild(chart, "chart.view.main");
            const areas = structureAreas(graph);
            compare(areas.length, project.structures.count, "The chart retains each structure area " + phase);
            verify(areas.length > 0, "The fit fixture supplies a structure area to compare");
            const ink = ["meas", "calc", "bkg"].map(name => findChild(chart, "chart.series." + name));
            ink.push(findChild(chart, "chart.measured"));
            if (running) {
                verify(ink.every(item => item.visible), "The held running chart shows its ordinary measured, calculated and background layers");
            } else {
                // Isolate the settled fill as a second check. The running
                // comparison with the other layers exercises the normal scene.
                ink.forEach(item => item.visible = false);
            }
            return areas.map(area => {
                if (running)
                    verify(project.fit.running && held(), "The scan handover is held before capturing " + file);
                const colour = area.color, opacity = area.opacity;
                const lower = seriesPoints(area.lowerSeries), upper = seriesPoints(area.upperSeries);
                const series = observeSeries();
                appWindow.update();
                verify(waitForRendering(appWindow.contentItem), "The chart must render with the fill enabled");
                const on = grabImage(appWindow.contentItem), box = plotBox(graph, on);
                let off, offBox;
                // Empty the fill's geometry and leave its separate outline.
                // A transparent AreaSeries colour selects Qt's theme colour.
                area.upperSeries.clear();
                area.lowerSeries.clear();
                try {
                    appWindow.update();
                    verify(waitForRendering(appWindow.contentItem), "The chart must render without the fill");
                    off = grabImage(appWindow.contentItem);
                    offBox = plotBox(graph, off);
                    compare(area.upperSeries.count, 0, "The off capture has no upper fill edge");
                    compare(area.lowerSeries.count, 0, "The off capture has no lower fill edge");
                } finally {
                    area.upperSeries.replace(upper.map(point => Qt.point(point.x, point.y)));
                    area.lowerSeries.replace(lower.map(point => Qt.point(point.x, point.y)));
                }
                compare([off.width, off.height], [on.width, on.height], "Both captures must use the same physical raster");
                compare(offBox, box, "Both captures must use the same axes and plot bounds");
                compare(observeSeries(), series, "The measured and calculated curves must stay fixed between captures");
                if (running)
                    verify(project.fit.running && held(), "The scan handover is held through both captures of " + file);
                const background = chart.colors.chartBackground;
                const found = Drawing.fillPixels(on, off, box, lower, upper, colour, opacity, background);
                const missing = Drawing.fillPixels(off, off, box, lower, upper, colour, opacity, background);
                console.info("SEQUENTIAL_FILL", phase, file, area.objectName, JSON.stringify({found, missing, box, offBox}));
                compare(missing.candidates, found.candidates, "Both comparisons must use the same clear interior pixels");
                verify(!Drawing.fillVisible(missing), "The rendered control without the fill must fail the same check");
                return {phase, file, area: area.objectName, found, missing};
            });
        }
        function liveFillPair(input, held) {
            const series = observeSeries();
            compare(measuredErrors(series.measured, input.measured), 0, "The held chart shows the expected observations");
            compare(anchoredInput(series.points).file, input.file, "The held chart shows the expected calculation");
            const frame = snapshot(series);
            verify(frame && frame.running, "The expected chart rendered while the fit was running: " + input.file);
            captures.push(frame);
            return captureFills("running", input.file, held);
        }
        function captureRunningFills(project) {
            const fit = project.fit, receipts = [];
            const workerHeld = () => SettingsProof.scanStopReady(project);
            for (let index = 0; index < files.length - 1; ++index) {
                tryVerify(() => workerHeld() && fit.scanPatternUpdates >= index + 1, 8000,
                          "A rendered frame reaches the next-file hold: " + files[index]);
                compare(SettingsProof.scanStopFacts(project).file, files[index + 1], "Hold the worker on the following file");
                receipts.push(...liveFillPair(inputs[index], workerHeld));
                if (index < files.length - 2)
                    verify(SettingsProof.resumeHeldScanFile(project), "The worker can advance to the next hold");
            }
            // The desktop applies the live fitted pattern on the GUI thread.
            // Its final readback uses the background pool, so it can wait
            // while we capture the last live frame before the fit finishes.
            SettingsProof.withBackgroundWorkHeld(() => {
                SettingsProof.releaseScanStop();
                const last = inputs[inputs.length - 1];
                const finishing = () => fit.scanFitted === files.length && project.calculating;
                tryVerify(() => fit.running && finishing() && measuredErrors(seriesPoints(measuredLine), last.measured) === 0,
                          8000, "The last live file renders before the final readback");
                receipts.push(...liveFillPair(last, finishing));
            });
            return receipts;
        }
        function unfilled(receipts) {
            return receipts.filter(receipt => !Drawing.fillVisible(receipt.found))
                .map(receipt => receipt.phase + " " + receipt.file + " " + receipt.area);
        }
        function test_pixel_observer_rejects_stale_and_empty_drawing() {
            const box = {
                x: 0,
                y: 0,
                width: 100,
                height: 100,
                left: 0,
                right: 10,
                bottom: 0,
                top: 10,
                ratio: 1
            };
            const ink = {
                r: 0.8,
                g: 0.1,
                b: 0.2,
                a: 1
            };
            const current = [
                {
                    x: 0,
                    y: 6
                },
                {
                    x: 10,
                    y: 6
                }
            ], initial = [
                {
                    x: 1,
                    y: 2
                },
                {
                    x: 9,
                    y: 2
                }
            ];
            function image(sample) {
                return {
                    width: 100,
                    red: (x, y) => sample(x, y)[0],
                    green: (x, y) => sample(x, y)[1],
                    blue: (x, y) => sample(x, y)[2]
                };
            }
            const white = [255, 255, 255], rose = [204, 25.5, 51];
            const ordinary = image((x, y) => y === 40 && x >= 5 && x <= 94 ? rose : white);
            verify(Drawing.currentVisible(Drawing.calculatedPixels(ordinary, box, current, ink, initial)), "The pixel observer must accept a real current-only line with a visible positive control");
            const ghost = image((x, y) => (y === 40 || y === 80) && x >= 5 && x <= 94 ? rose : white);
            verify(!Drawing.currentVisible(Drawing.calculatedPixels(ghost, box, current, ink, initial)), "An extra stale line cannot hide behind a current series object");
            const faded = image((x, y) => y === 80 && x >= 5 && x <= 94 ? rose.map(value => 255 + 0.25 * (value - 255)) : y === 40 && x >= 5 && x <= 94 ? rose : white);
            verify(!Drawing.currentVisible(Drawing.calculatedPixels(faded, box, current, ink, initial)), "A faded stale line must also fail rather than escape a solid-colour-only pixel observer");
            verify(!Drawing.currentVisible(Drawing.calculatedPixels(image(() => white), box, current, ink, initial)), "An empty or unavailable renderer cannot pass the current-curve gate");
            const lower = [], upper = [];
            for (let i = 0; i <= 10; ++i) {
                lower.push({
                    x: i,
                    y: 2
                });
                upper.push({
                    x: i,
                    y: 8
                });
            }
            const fill = {
                r: 1,
                g: 0.4,
                b: 0,
                a: 0.25
            }, background = {
                r: 1,
                g: 1,
                b: 1,
                a: 1
            };
            const filled = image((x, y) => y > 20 && y < 80 ? [255, 216.75, 191.25] : white);
            const blank = image(() => white);
            verify(Drawing.fillVisible(Drawing.fillPixels(filled, blank, box, lower, upper, fill, 1, background)), "The fill observer must accept coloured interior pixels of a real area");
            verify(!Drawing.fillVisible(Drawing.fillPixels(blank, blank, box, lower, upper, fill, 1, background)), "A nonempty area without drawn interior cannot pass");
            verify(!Drawing.fillVisible(Drawing.fillPixels(filled, blank, box, lower, upper, fill, 0, background)), "An invisible structure area cannot pass from matching unrelated pixels");
        }
        function test_drawn_pattern_data() {
            return [
                {
                    tag: "current",
                    kind: "current"
                },
                {
                    tag: "fills",
                    kind: "fills"
                }
            ];
        }
        function checkPair(frame, calculations, expectedFile = "") {
            const points = frame.pixels.points;
            const input = anchoredInput(points);
            if (expectedFile)
                compare(input.file, expectedFile, "The completed chart belongs to the last fitted input");
            compare(points.map(point => point.x), input.grid, "The calculated curve covers exactly the unexcluded grid of its input");
            frame.file = input.file;
            frame.measuredWrong = measuredErrors(frame.measured, input.measured);
            compare(frame.measuredWrong, 0, "The chart measurements must come from the input whose calculation is drawn");
            // The final preview recalculates from its saved parameter row.
            // The worker CSV records the live fit before that readback.
            if (frame.running) {
                const csv = calculations.get(input.file);
                verify(points.every(point => {
                    const value = csv.get(point.x);
                    return value && Math.abs(point.y - value.y) <= value.tolerance;
                }), "The live chart curve agrees with the separately named fit CSV for " + input.file);
            }
            return analyze(frame);
        }
        function test_drawn_pattern(data) {
            captureKind = data.kind;
            Preferences.showFitResults = false; // Keep the summary overlay off the final chart capture.
            setupScan();
            compare(Preferences.patternYScale, "linear", "The drawing witness uses the ordinary fresh linear axis, with no presentation transform ambiguity");
            appWindow.update();
            verify(waitForRendering(appWindow.contentItem), "The initial series completes its next scene-synchronized frame");
            const opened = firstCurve(data.kind);
            verify(opened !== null, "The opened scan keeps its series while its first picture is taken");
            const initialSeries = opened.series, initial = opened.frame;
            verify(initial !== null && initial.calculation.pixels >= 40 && initial.calculation.offCurve === 0,
                   "The pixel observer must positively see the initial real calculated curve at its current physical coordinates");
            compare(measuredErrors(initial.measured, inputs[0].measured), 0,
                    "The initial measured series is the first scan input");
            const project = Session.project, fit = project.fit;
            const hold = data.kind === "fills";
            if (hold)
                verify(SettingsProof.armScanStops(project, files.slice(1)), "The worker can be held after each of the first two files");
            const started = Date.now();
            let examined = -1;
            let runningFills = [];
            const seen = new Set([initialSeries.signature + initialSeries.measuredSignature]);
            try {
                Ui.click(test, Probe, appWindow, "statusBar.fit.button");
                verify(fit.running, "The real Start fitting button must launch the sequential worker");
                // Keep watching through the finishing projection, even after
                // the worker's fitted-file count reaches its total.
                if (hold)
                    runningFills = captureRunningFills(project);
                while (!hold && fit.running && Date.now() - started < 25000) {
                    appWindow.update();
                    wait(10);
                    if (fit.running && examined !== seriesRevision) {
                        examined = seriesRevision;
                        const series = observeSeries();
                        const pair = series.signature + series.measuredSignature;
                        const frame = seen.has(pair) ? null : snapshot(series);
                        if (frame) {
                            captures.push(frame);
                            seen.add(pair);
                        }
                    }
                }
            } finally {
                if (hold)
                    SettingsProof.releaseScanStop();
            }
            tryVerify(() => !fit.running, Math.max(1000, 25000 - (Date.now() - started)),
                      "The real worker and its completion projection must finish");
            if (hold) {
                const held = SettingsProof.scanStopFacts(project);
                verify(SettingsProof.clearScanStop(), "Release the scoped scan observer after the run");
                verify(held.entered === 2 && held.exited === 2 && !held.expired,
                       "The two native worker holds completed without expiry");
            }
            verify(fit.scanFitted === 3 && fit.outcome === "success", "All three real scan files must finish with their ordinary scientific iteration limit");
            const calculations = new Map(files.map(file => [file, savedCalculation(file)]));
            const running = captures;
            for (const frame of running)
                checkPair(frame, calculations);
            appWindow.update();
            verify(waitForRendering(appWindow.contentItem), "The final chart must finish rendering after the fit");
            const finalFrame = snapshot(observeSeries());
            verify(finalFrame && !finalFrame.running, "Capture the final displayed chart after the fit");
            checkPair(finalFrame, calculations, files[2]);
            console.info("SEQUENTIAL_CAPTURE", data.kind, JSON.stringify(running.map(receipt)));
            verify(new Set(running.map(frame => frame.file)).size >= 2,
                   "The witness must inspect two distinct current patterns while the real scan is still running");
            const first = running[0];
            const other = running.find(frame => frame.file !== first.file);
            const reference = anchoredInput(first.pixels.points);
            verify(measuredErrors(other.measured, reference.measured) > 0,
                   "The same comparison must reject one captured curve paired with another real file's measurements");
            if (data.kind === "current") {
                verify(running.some(frame => frame.calculation.separatedInitial >= 10), "The initial and current curves must separate in visible space so a retained initial curve cannot escape the pixel check");
                for (const frame of [...running, finalFrame]) {
                    verify(frame.signature !== initial.signature, "The chart replaces its initial calculated curve");
                    compare(frame.calculatedCount, 1, "Exactly one calculated series is visible in each scan frame");
                    verify(Drawing.currentVisible(frame.calculation), "Every drawn calculated-colour pixel must follow the current curve; no stale initial pattern may remain");
                }
            } else {
                for (const frame of running)
                    compare(frame.structureAreaCount, Session.project.structures.count, "Every linked structure must retain its visible nonempty area during the running fit");
                compare([...new Set(runningFills.map(receipt => receipt.file))], running.map(frame => frame.file),
                        "Every distinct captured running pattern has its own rendered fill comparison");
                const receipts = [...runningFills, ...captureFills("settled", finalFrame.file)];
                compare(unfilled(receipts), [], "Clear interior pixels must be filled for each running file and after Fit");
                const firstFileBlank = receipts.map(receipt => receipt.phase === "running" && receipt.file === files[0]
                    ? Object.assign({}, receipt, {found: receipt.missing}) : receipt);
                compare(unfilled(firstFileBlank), runningFills.filter(receipt => receipt.file === files[0])
                    .map(receipt => "running " + receipt.file + " " + receipt.area),
                    "The rendered empty capture must fail even when only the first running fill is missing");
            }
        }
    }
}
