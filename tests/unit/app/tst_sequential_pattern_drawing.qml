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
        property var measuredLine: null
        property var calculatedLine: null
        property int seriesRevision: 0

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
            Preferences.showFitResults = savedFitResults;
            if (savedMeasuredStyle !== null)
                Preferences.patternMeasuredStyle = savedMeasuredStyle;
            if (Session.project && Session.project.fit.running) {
                Session.project.fit.cancel();
                tryVerify(() => !Session.project.fit.running, 10000, "The real scan worker must stop before the chart is destroyed");
            }
            Session.closeProject();
            if (appWindow) {
                appWindow.close();
                appWindow.destroy();
            }
            appWindow = null;
            chart = null;
            measuredLine = null;
            calculatedLine = null;
            captures = [];
            initialPoints = [];
        }
        function setupScan() {
            AppState.reset();
            appWindow = factory.createObject(null);
            verify(appWindow !== null, "Sequential drawing uses the actual Main window");
            appWindow.requestActivate();
            tryCompare(appWindow, "active", true, 2000, "The real scan window must receive pointer input");
            projectRoot = SettingsProof.copyProject(Probe.repoUrl(fixture));
            verify(String(projectRoot) !== "", "The saved three-file scan must be copied before fitting");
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
        function measuredInput(file) {
            const points = new Map();
            for (const row of Probe.readFile(fixture + "/experiments/d20_scan/" + file).split("\n")) {
                const cells = row.trim().split(/\s+/).map(Number);
                if (cells.length === 3 && cells.every(Number.isFinite))
                    points.set(Math.round(cells[0] * 10000) / 10000, cells[1]);
            }
            verify(points.size > 0, "The independently supplied measured file must be readable: " + file);
            return points;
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
        function identify(frame, references) {
            return references.filter(reference => frame.pixels.points.every(point => {
                const value = reference.calculated.get(point.x);
                return value && Math.abs(point.y - value.y) <= value.tolerance;
            }));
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
            if (running !== fit.running || (running && fit.scanFitted >= fit.scanTotal))
                return null;
            if (revision !== seriesRevision) {
                const drawn = observeSeries();
                if (drawn.signature !== series.signature || drawn.measuredSignature !== series.measuredSignature)
                    return null;
            }
            const record = {
                file: "",
                running,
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
            p.image.save("sequential-" + captureKind + "-" + (frame.file || "initial") + ".png");
            console.info("SEQUENTIAL_FRAME", JSON.stringify(receipt(frame)));
            return frame;
        }
        function checkSettledFills() {
            const graph = findChild(chart, "chart.view.main");
            const areas = structureAreas(graph);
            compare(areas.length, Session.project.structures.count, "The settled chart retains each structure area");
            verify(areas.length > 0, "The fit fixture supplies a structure area to compare");
            // The densely sampled measured points cover the fill's interior.
            // Keep the data and axes while clearing the overplotted ink for
            // both captures. The window is destroyed after the comparison.
            findChild(chart, "chart.measured").visible = false;
            for (const name of ["meas", "calc", "bkg"])
                findChild(chart, "chart.series." + name).visible = false;
            for (const area of areas) {
                const colour = area.color, opacity = area.opacity;
                const lower = seriesPoints(area.lowerSeries), upper = seriesPoints(area.upperSeries);
                const series = observeSeries();
                appWindow.update();
                verify(waitForRendering(appWindow.contentItem), "The chart must render with the fill enabled");
                const on = grabImage(appWindow.contentItem), box = plotBox(graph, on);
                let off;
                // Empty the fill's geometry and leave its separate outline.
                // A transparent AreaSeries colour selects Qt's theme colour.
                area.upperSeries.clear();
                area.lowerSeries.clear();
                try {
                    appWindow.update();
                    verify(waitForRendering(appWindow.contentItem), "The chart must render without the fill");
                    off = grabImage(appWindow.contentItem);
                    compare(area.upperSeries.count, 0, "The off capture has no upper fill edge");
                    compare(area.lowerSeries.count, 0, "The off capture has no lower fill edge");
                } finally {
                    area.upperSeries.replace(upper.map(point => Qt.point(point.x, point.y)));
                    area.lowerSeries.replace(lower.map(point => Qt.point(point.x, point.y)));
                }
                compare([off.width, off.height], [on.width, on.height], "Both captures must use the same physical raster");
                compare(plotBox(graph, off), box, "Both captures must use the same axes and plot bounds");
                compare(observeSeries(), series, "The measured and calculated curves must stay fixed between captures");
                const background = chart.colors.chartBackground;
                const found = Drawing.fillPixels(on, off, box, lower, upper, colour, opacity, background);
                const missing = Drawing.fillPixels(off, off, box, lower, upper, colour, opacity, background);
                console.info("SEQUENTIAL_FILL", area.objectName, JSON.stringify({found, missing}));
                verify(Drawing.fillVisible(found), "The fill must colour clear interior pixels of the settled area");
                compare(missing.candidates, found.candidates, "Both comparisons must use the same clear interior pixels");
                verify(!Drawing.fillVisible(missing), "The rendered control without the fill must fail the same check");
            }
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
        function test_drawn_pattern(data) {
            captureKind = data.kind;
            if (data.kind === "fills")
                Preferences.showFitResults = false; // Keep the summary overlay off the paired captures.
            setupScan();
            compare(Preferences.patternYScale, "linear", "The drawing witness uses the ordinary fresh linear axis, with no presentation transform ambiguity");
            appWindow.update();
            verify(waitForRendering(appWindow.contentItem), "The initial series completes its next scene-synchronized frame");
            const initialSeries = observeSeries();
            const initial = snapshot(initialSeries);
            if (initial !== null)
                analyze(initial);
            verify(initial !== null && initial.calculation.pixels >= 40 && initial.calculation.offCurve === 0,
                   "The pixel observer must positively see the initial real calculated curve at its current physical coordinates");
            const inputs = files.map(file => measuredInput(file));
            compare(measuredErrors(initial.measured, inputs[0]), 0,
                    "The initial measured series is the first scan input");
            const fit = Session.project.fit;
            Ui.click(test, Probe, appWindow, "statusBar.fit.button");
            verify(fit.running, "The real Start fitting button must launch the sequential worker");
            const started = Date.now();
            let examined = -1;
            const seen = new Set([initialSeries.signature + initialSeries.measuredSignature]);
            // The final preview reads back the final dataset after the worker.
            // Witness the in-flight handovers before that completion projection.
            while (fit.running && fit.scanFitted < fit.scanTotal && Date.now() - started < 25000) {
                appWindow.update();
                wait(10);
                if (!fit.running || fit.scanFitted >= fit.scanTotal || examined === seriesRevision)
                    continue;
                examined = seriesRevision;
                const series = observeSeries();
                const pair = series.signature + series.measuredSignature;
                if (seen.has(pair))
                    continue;
                const frame = snapshot(series);
                if (frame) {
                    captures.push(frame);
                    seen.add(pair);
                }
            }
            tryVerify(() => !fit.running, Math.max(1000, 25000 - (Date.now() - started)),
                      "The real worker and its completion projection must finish");
            verify(fit.scanFitted === 3 && fit.outcome === "success", "All three real scan files must finish with their ordinary scientific iteration limit");
            const references = files.map((file, i) => ({file, measured: inputs[i], calculated: savedCalculation(file)}));
            const running = captures;
            for (const frame of running) {
                const candidates = identify(frame, references);
                compare(candidates.length, 1, "The drawn calculated curve must match exactly one fitted input's saved result");
                const reference = candidates[0];
                frame.file = reference.file;
                frame.measuredWrong = measuredErrors(frame.measured, reference.measured);
                analyze(frame);
            }
            console.info("SEQUENTIAL_CAPTURE", data.kind, JSON.stringify(running.map(receipt)));
            verify(new Set(running.map(frame => frame.file)).size >= 2,
                   "The witness must inspect two distinct current patterns while the real scan is still running");
            for (const frame of running)
                compare(frame.measuredWrong, 0, "Each running frame's measurements must come from the input whose calculated curve is drawn");
            const first = running[0];
            const other = running.find(frame => frame.file !== first.file);
            const reference = identify(first, references)[0];
            verify(measuredErrors(other.measured, reference.measured) > 0,
                   "The same comparison must reject one captured curve paired with another real file's measurements");
            if (data.kind === "current") {
                verify(running.some(frame => frame.calculation.separatedInitial >= 10), "The initial and current curves must separate in visible space so a retained initial curve cannot escape the pixel check");
                let previous = initial.signature;
                for (const frame of running) {
                    verify(frame.signature !== initial.signature && frame.signature !== previous, "The published calculated curve must change with each distinct running file, rather than retaining the initial curve");
                    previous = frame.signature;
                    compare(frame.calculatedCount, 1, "Exactly one visible calculated series must remain during a sequential fit");
                    verify(Drawing.currentVisible(frame.calculation), "Every drawn calculated-colour pixel must follow the current curve; no stale initial pattern may remain");
                }
            } else {
                for (const frame of running)
                    compare(frame.structureAreaCount, Session.project.structures.count, "Every linked structure must retain its visible nonempty area during the running fit");
                checkSettledFills();
            }
        }
    }
}
