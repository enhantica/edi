import QtQuick
import "ApprovedPalette.js" as Approved
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiChartReference 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "UiInteraction.js" as Ui
import "E04Review.js" as Review

//  gates 3-5, O1-O3. Values come from the test-only crysta oracle.
// The observer associates synchronised point state with its own frame-swap clock.
TestCase {
    id: test
    name: "E04T9PatternChart"
    when: windowShown
    property var appWindow
    property var chart
    property int savedTheme
    property string savedAnalysisYScale
    property string savedPointerMode
    property string savedExperimentYScale
    Component {
        id: application
        Main {}
    }
    Component {
        id: flightControl
        Rectangle {
            width: 2
            height: 2
            color: "transparent"
            NumberAnimation on x {
                from: 0
                to: 20
                duration: 200
                loops: Animation.Infinite
            }
        }
    }
    property var animation
    property var savedMeasuredStyle
    function init() {
        savedMeasuredStyle = typeof Preferences.patternMeasuredStyle === "string" ? Preferences.patternMeasuredStyle : null;
        if (savedMeasuredStyle !== null)
            Preferences.patternMeasuredStyle = "linePoints";
        savedPointerMode = Preferences.patternPointerMode;
        Preferences.patternPointerMode = "zoom";
        savedAnalysisYScale = Preferences.analysisYScale;
        savedExperimentYScale = Preferences.experimentYScale;
        Preferences.analysisYScale = "linear";
        Preferences.experimentYScale = "linear";
        savedTheme = Style.Colors.theme;
        Style.Colors.theme = Style.Colors.Themes.LightTheme;
        Session.closeProject();
        appWindow = application.createObject(null);
        verify(appWindow !== null, " gate 5 requires the production app window");
        animation = flightControl.createObject(appWindow.contentItem);
    }
    function cleanup() {
        if (savedMeasuredStyle !== null)
            Preferences.patternMeasuredStyle = savedMeasuredStyle;
        ChartOracle.disarm();
        animation.destroy();
        Session.closeProject();
        appWindow.destroy();
        Style.Colors.theme = savedTheme;
        Preferences.patternPointerMode = savedPointerMode;
        Preferences.analysisYScale = savedAnalysisYScale;
        Preferences.experimentYScale = savedExperimentYScale;
    }
    function open(path, page) {
        Session.openProject(Probe.repoUrl(path));
        verify(Session.hasProject, " gate 5 opens its independently declared dataset");
        Ui.click(test, Probe, appWindow, "appBar.tab." + page);
        tryVerify(() => Review.find(Ui.page(appWindow), "chart") !== null, 5000, " gate 5 the selected page shows the real chart");
        chart = Review.find(Ui.page(appWindow), "chart");
        tryVerify(() => ChartOracle.points(ChartOracle.object(chart, "chart.series.calc")).length > 0, 10000, " gate 5 waits for actual asynchronous calculated points");
        tryVerify(() => Ui.rendered(chart), 5000, " gate 5 pointer input starts on the selected rendered chart");
        for (let frame = 0; frame < 2; ++frame)
            verify(waitForRendering(appWindow.contentItem, 5000), " gate 5 layout and plot geometry settle in actual rendered frames before input");
    }
    function object(name) {
        const result = ChartOracle.object(chart, name);
        verify(result !== null, " P5 chart contract exposes " + name);
        return result;
    }
    // The place of a control, read again until two readings agree: a pointer's target is worked out from it.
    function placeStands(item, why) {
        let before = "";
        tryVerify(() => {
            const at = item.mapToItem(null, 0, 0), now = [at.x, at.y, item.width, item.height, item.from, item.to].join(" "), still = now === before;
            before = now;
            if (!still)
                waitForRendering(appWindow.contentItem, 100);
            return still;
        }, 5000, why);
    }
    // A change of the range is drawn as a movement: each reading waits until the view stands.
    function stands(axis, why) {
        let before = [NaN, NaN];
        tryVerify(() => {
            const now = [axis.min, axis.max], still = now[0] === before[0] && now[1] === before[1];
            before = now;
            if (!still)
                wait(200);
            return still;
        }, 10000, why);
    }
    function chooseYScale(index, label) {
        const combo = object("chart.toolbar.yscale");
        mouseClick(combo, combo.width / 2, combo.height / 2);
        tryCompare(combo.popup, "opened", true, 2000, " owner y-scale drop-down opens through real pointer input");
        const list = combo.popup.contentItem;
        tryVerify(() => list.itemAtIndex(index) !== null, 2000, " owner y-scale popup materialises the requested entry");
        const entry = list.itemAtIndex(index);
        compare(entry.text, label, " owner y-scale popup names the independently requested transformation");
        mouseClick(entry, entry.width / 2, entry.height / 2);
        tryCompare(combo, "currentIndex", index, 2000, " owner y-scale popup input selects the requested transformation");
        tryCompare(combo.popup, "opened", false, 2000, " owner y-scale popup closes after selection");
        tryCompare(combo.popup, "visible", false, 2000, " owner y-scale popup finishes its closing transition before the next real input");
    }
    function maximum(points) {
        return Math.max(...points.filter(p => isFinite(p.y)).map(p => p.y));
    }
    function approvedPalette(dark) {
        const scheme = Approved.getScheme(Preferences);
        const heading = {"main": "Main", "colourBlindSafe": "Colour-blind safe"}[scheme];
        verify(heading, "The default chart uses an approved ADR-0084 scheme");
        const document = SettingsProof.repoText("data/palettes/PROVENANCE.md");
        const section = document.split("### " + heading + "\n")[1]?.split("\n### ")[0] ?? "";
        const roles = {};
        for (const line of section.split("\n")) {
            const row = /^\| (total_calculation|background|difference) \| 0 \| `(#[0-9A-F]{6})` \| `(#[0-9A-F]{6})` \|$/.exec(line);
            if (row)
                roles[row[1]] = row[dark ? 3 : 2].toLowerCase();
        }
        compare(Object.keys(roles).sort(), ["background", "difference", "total_calculation"],
                "The independently approved scheme gives all three chart role colours");
        roles.measured = Approved.patternColours(SettingsProof, scheme, 1, dark)[0];
        return roles;
    }
    function corpusPages() {
        const result = [];
        ChartOracle.datasets().forEach(row => ["experiment", "analysis"].forEach(page => result.push({
                    tag: row.tag + "-" + page,
                    path: row.path,
                    page: page
                })));
        return result;
    }
    function test_series_toolbar_and_uncertainties_data() {
        return corpusPages();
    }
    function test_series_toolbar_and_uncertainties(data) {
        const expected = ChartOracle.reference(data.path);
        open(data.path, data.page);
        ["meas", "calc", "bkg", "resid"].forEach(key => {
            const points = ChartOracle.points(object("chart.series." + key));
            verify(points.length > 0, " I16 all measured and calculated category series are drawn");
            points.filter(p => isFinite(p.x)).forEach(p => {
                const r = expected.x.indexOf(p.x);
                verify(r >= 0, " gate 1 drawn x has provenance in independently loaded crysta data");
                compare(p.y, expected[key][r], " gate 1 drawn value equals independent crysta category");
            });
        });
        ["yscale", "legend", "hover", "pan", "zoom", "reset"].forEach(key => {
            const button = object("chart.toolbar." + key);
            verify(button.visible && button.width > 0 && button.height > 0, " I27 each toolbar command has a visible pointer target");
            if (key !== "yscale")
                verify(Math.abs(button.width - button.height) < 1, " I27 toolbar buttons are square");
        });
        const reset = object("chart.toolbar.reset");
        compare(reset.fontIcon, "ed:home", " owner chart item 2 uses the Home reset icon");
        const residualTitle = object("chart.title.residual").text;
        compare(residualTitle.replace(/<[^>]*>/g, ""), "meas − calc", "The residual axis names the measured-minus-calculated values");
        const colouredOperands = [];
        const operandPattern = /<font color="([^"]+)">([^<]+)<\/font>/g;
        let operand;
        while ((operand = operandPattern.exec(residualTitle)) !== null)
            colouredOperands.push(operand);
        compare(colouredOperands.length, 2, "Both residual-title operands carry their series colours");
        compare(colouredOperands[0][2], "meas", "The residual title starts with the measured operand");
        compare(colouredOperands[1][2], "calc", "The residual title ends with the calculated operand");
        compare(colouredOperands[0][1].toLowerCase(), String(object("chart.series.meas").color).toLowerCase(), "The measured residual-title operand uses the measured series colour");
        compare(colouredOperands[1][1].toLowerCase(), String(object("chart.series.calc").color).toLowerCase(), "The calculated residual-title operand uses the calculated series colour");
        verify(chart.topMargin > 0, " owner chart margins keep a positive gap around the toolbar and x title");
        compare(chart.bottomMargin, chart.topMargin, " owner chart margins reserve the same gap below the x-title band as above the toolbar");
        compare(chart.toolbarGap, chart.topMargin, " owner chart margins reserve the same gap below and above the toolbar");
        const controls = Review.descendants(chart).filter(item => item.visible && item.width > 0 && item.height > 0 && String(item.objectName).startsWith("chart.toolbar.") && (typeof item.currentIndex === "number" || typeof item.checked === "boolean"));
        const toolbarTop = Math.min(...controls.map(item => item.mapToItem(chart, 0, 0).y));
        const toolbarBottom = Math.max(...controls.map(item => item.mapToItem(chart, 0, item.height).y));
        const main = object("chart.view.main");
        const mainAt = main.mapToItem(chart, 0, 0);
        verify(Math.abs(toolbarTop - chart.topMargin) < 1, " owner chart margin is realised above the actual toolbar button");
        const rightInset = chart.width - mainAt.x - main.plotArea.x - main.plotArea.width;
        verify(rightInset > 0, "The plot's right margin and the matching toolbar gap remain positive");
        verify(Math.abs(mainAt.y + main.plotArea.y - toolbarBottom - rightInset) < 1, "The gap below the toolbar equals the actual plot's right margin");
        const title = object("chart.title.x");
        // The label is centred in its reserved title band; its normal leading
        // is distinct from the owner's equal margin outside that band.
        const titleAt = title.mapToItem(chart, 0, 0);
        verify(Math.abs(chart.height - (titleAt.y + title.height / 2 + chart.xTitleHeight / 2) - chart.bottomMargin) < 1, " owner chart margin is realised below the actual centred x-title band");
        const scale = object("chart.toolbar.yscale");
        compare(scale.count, 3, " owner y-scale drop-down retains linear, square root and log choices");
        ["Linear", "Square root", "Log"].forEach((name, index) => compare(scale.textAt(index), name, " owner y-scale choices keep their independently declared order"));
        verify(Math.abs(scale.height - object("chart.toolbar.reset").height) < 1, " owner y-scale drop-down shares the toolbar buttons' height");
        const scaleAt = scale.mapToItem(chart, 0, 0);
        // One row; the buttons it has no room for stand in its More popup (ADR-0090 point 7).
        const row = object("chart.toolbar"), more = object("chart.toolbar.more");
        const buttons = ["legend", "hover", "pan", "zoom", "reset"].map(key => object("chart.toolbar." + key));
        const moved = buttons.filter(button => row.overflow.includes(button));
        verify(!row.overflow.includes(scale) && !moved.includes(object("chart.toolbar.reset")),
               "The y-scale selector and Reset keep their place in the row");
        buttons.filter(button => !moved.includes(button)).forEach(button => {
            const point = button.mapToItem(chart, 0, 0);
            verify(scaleAt.x >= 0 && Math.abs(point.y - scaleAt.y) < 1 && scaleAt.x + scale.width < point.x &&
                   point.x + button.width <= chart.width,
                   "The y-scale selector precedes the toolbar buttons on one line: " + button.objectName + " at " + point);
        });
        if (moved.length > 0) {
            verify(more.visible, "More is shown while the row has no room for every button");
            placeStands(more, "More stands before the pointer presses it");
            mouseClick(more);
            const popup = findChild(row, "chart.toolbar.more.popup");
            tryCompare(popup, "opened", true, 2000, "A click opens the More popup");
            moved.forEach(button => {
                const copy = Ui.find(popup.contentItem, button.objectName + ".overflow");
                verify(copy && copy.enabled === button.enabled && Ui.clickPoint(copy) !== null,
                       "A button the row has no room for can be clicked in More: " + button.objectName);
            });
            popup.close();
            tryCompare(popup, "opened", false, 2000, "The More popup closes again");
        }
        verify(object("chart.toolbar.zoom").checked, " I27 the explicitly selected shared box-zoom choice is active");
        verify(!object("chart.toolbar.pan").checked, " I27 pan and box zoom exclude each other");
        compare(maximum(ChartOracle.points(object("chart.series.calc"))), expected.maximum, " I18 calculated maximum survives chart decimation");
        verify(object("chart.measured") !== null, " I26 selected measured layer draws uncertainty bars and markers");
        [false, true].forEach(dark => {
            Style.Colors.theme = dark ? Style.Colors.Themes.DarkTheme : Style.Colors.Themes.LightTheme;
            const reference = approvedPalette(dark);
            const colors = {
                calc: reference.total_calculation.toLowerCase(),
                bkg: reference.background.toLowerCase(),
                resid: reference.difference.toLowerCase(),
                meas: reference.measured
            };
            ["calc", "bkg", "resid", "meas"].forEach(key => tryVerify(() => String(object("chart.series." + key).color).toLowerCase() === colors[key], 2000, " I23 Qt series colors equal independently committed light and dark palettes"));
        });
    }
    function test_pointer_ranges_and_scaled_axis_labels_data() {
        return corpusPages();
    }
    function test_pointer_ranges_and_scaled_axis_labels(data) {
        open(data.path, data.page);
        const axis = object("chart.axis.x");
        const graph = ChartOracle.graph(chart);
        const plot = ChartOracle.plot(chart);
        verify(graph !== null && plot.width > 0, " I27 pointer tests reach the actual Graphs plot area");
        stands(axis, "The opened pattern comes to rest before its range is read");
        const left = axis.min, right = axis.max, span = right - left;
        mouseWheel(graph, plot.x + plot.width / 4, plot.y + plot.height / 2, 0, 120);
        tryVerify(() => axis.min !== left, 10000, " seam 19 the wheel zoom begins");
        stands(axis, " seam 19 the wheel zoom comes to rest");
        verify(Math.abs(axis.min - (left + .05 * span)) < 1e-6 && Math.abs(axis.max - (left + .85 * span)) < 1e-6, " seam 19 wheel zoom keeps pointer anchor fixed and scales span by point eight: " +
               [left, right, axis.min, axis.max].join(", "));
        mouseClick(object("chart.toolbar.reset"));
        tryVerify(() => Math.abs(axis.min - left) < 1e-6 && Math.abs(axis.max - right) < 1e-6, 2000, " I27 reset restores the entire shared x range");
        mouseClick(object("chart.toolbar.pan"));
        verify(!object("chart.toolbar.zoom").checked, " I27 enabling pan switches box zoom off");
        const panStart = Math.round(plot.x + plot.width / 2);
        const panEnd = Math.round(plot.x + plot.width * .6);
        const panDistance = (panEnd - panStart) / plot.width * span;
        mousePress(graph, panStart, plot.y + plot.height / 2);
        mouseMove(graph, panEnd, plot.y + plot.height / 2);
        mouseRelease(graph, panEnd, plot.y + plot.height / 2);
        tryVerify(() => Math.abs(axis.min - (left - panDistance)) < 1e-6, 2000, " seam 19 a rightward pan shifts the range left by its integer pointer data distance");
        mouseClick(object("chart.toolbar.reset"));
        chooseYScale(1, "Square root");
        const sqrtPoints = ChartOracle.points(object("chart.series.calc"));
        const expected = ChartOracle.reference(data.path);
        compare(maximum(sqrtPoints), Math.sqrt(expected.maximum), " I21 sqrt selection transforms rendered values");
        chooseYScale(2, "Log");
        compare(maximum(ChartOracle.points(object("chart.series.calc"))), Math.log10(expected.maximum), " I21 log selection transforms rendered values");
        const residual = ChartOracle.points(object("chart.series.resid"));
        compare(maximum(residual), Math.max(...expected.resid.filter(v => isFinite(v))), " I21 residual stays linear under main-axis scale changes");
    }
    function test_real_slider_publication_and_requested_frame_data() {
        return ChartOracle.datasets();
    }
    function test_real_slider_publication_and_requested_frame(data) {
        open(data.path, "analysis");
        const analysis = Ui.page(appWindow);
        const parameters = Review.find(analysis, "group.parameters");
        const table = Review.find(parameters, "parameters.list");
        verify(table, "O1 reaches the real Analysis parameter table before moving its slider");
        const index = Probe.rows(table.sourceModel).findIndex(row => row.parameter && row.parameter.name === "length_a");
        verify(index >= 0, "O2 finds the authored cell length in the Analysis table");
        table.positionViewAtIndex(index, ListView.Contain);
        let nameCell;
        tryVerify(() => (nameCell = Ui.find(table, "parameters.name." + index, true)) && Ui.clickPoint(nameCell),
                  5000, "O2 exposes the cell-length name for a real pointer selection");
        const point = Ui.clickPoint(nameCell);
        mouseClick(nameCell, point.x, point.y);
        let slider;
        tryVerify(() => {
            slider = Ui.control(Probe, appWindow, "parameters.slider");
            return slider !== null && slider.enabled;
        }, 5000, " O1 latency starts from a real enabled Analysis slider");
        placeStands(slider, "O1 the slider and its limits stand before the pointer's targets are worked out");
        const selected = parameters.selected;
        verify(selected !== null && selected.name === "length_a", " O2 requested-state reference is the selected first cell parameter");
        // Keep the pointer down so slider limits stay fixed throughout each burst.
        const firstFraction = slider.position < 0.5 ? 0.75 : 0.25;
        const calculatedColour = approvedPalette(false).total_calculation;
        ["S1", "S2"].forEach(scenario => {
            const samples = [], calculationBaselines = [];
            for (let sample = 0; sample < 55; ++sample) {
                // Alternate two distinct physical targets; S2 starts opposite S1's final value.
                // QtTest dispatches integer mouse coordinates, so derive the reference from
                // the requested pixel before input rather than from a subpixel movement.
                const fraction = (sample + (scenario === "S2" ? 1 : 0)) % 2 === 0 ? firstFraction : 1 - firstFraction;
                const span = slider.to - slider.from;
                verify(span > 0, "O1 the real slider offers a nonzero range for the selected cell length");
                const handle = slider.handle ? slider.handle.width : 0;
                const x = Math.round(slider.leftPadding + handle / 2 + fraction * (slider.availableWidth - handle));
                // A value set by the slider takes six digits (ADR-0152).
                const requested = Number((slider.from + ((x - slider.leftPadding - handle / 2) / (slider.availableWidth - handle)) * (slider.to - slider.from)).toPrecision(6));
                verify(requested > slider.from && requested < slider.to,
                    "O1 both rounded pointer targets stay inside the current slider bounds");
                verify(Math.abs(selected.value - requested) >= span / 5,
                    "O1 each pointer target moves the value through a substantial part of the current slider range");
                const startX = Math.round(slider.leftPadding + handle / 2 + slider.visualPosition * (slider.availableWidth - handle));
                const expected = ChartOracle.reference(data.path, requested);
                verify(ChartOracle.arm(appWindow, chart, expected.maximum), " O2 independent frame observer attaches to actual Qt series and shared axis");
                verify(ChartOracle.publicationThreadIsGui(Session.project), " I5 observer connects directly to actual publication signal");
                ChartOracle.start();

                mousePress(slider, startX, slider.height / 2);
                verify(slider.pressed, " O1 real pointer input grabs the current slider handle before moving it");
                if (scenario === "S2") {
                    mouseMove(slider, slider.leftPadding + handle / 2 + .3 * (slider.availableWidth - handle), slider.height / 2);
                    mouseMove(slider, slider.leftPadding + handle / 2 + .7 * (slider.availableWidth - handle), slider.height / 2);
                }
                mouseMove(slider, x, slider.height / 2);
                const finalValue = selected.value;
                // Qt's handle geometry determines the exact value of real input. Compute its
                // independent reference before releasing, then use that final requested state.
                mouseRelease(slider, x, slider.height / 2);
                verify(Math.abs(finalValue - requested) < 1e-8, " O1 real pointer dispatch reaches the precomputed distinct requested slider value: " +
                    [scenario, sample, finalValue, requested, x, slider.from, slider.to, slider.availableWidth, handle].join(" "));
                tryVerify(() => ChartOracle.result().complete, 15000, " O2 completion is the swapped frame that synchronised the requested calculated maximum");
                verify(ChartOracle.guiPublication(), " I5 actual published signal is emitted on the GUI thread");
                verify(Math.abs(maximum(ChartOracle.points(object("chart.series.calc"))) - expected.maximum) <= 1e-12 * expected.maximum,
                       " L10 final slider position is actually presented");
                if (sample >= 5) {
                    samples.push(ChartOracle.result().latency_ms);
                    calculationBaselines.push(ChartOracle.calculationBaselineMs(data.path, requested));
                }
                const row = expected.calc.indexOf(expected.maximum);
                verify(ChartOracle.chartPixel(appWindow, chart, expected.x[row], expected.maximum, calculatedColour), " O3 grabbed final frame shows the independently requested maximum in calculated-series color");
            }
            samples.sort((a, b) => a - b);
            calculationBaselines.sort((a, b) => a - b);
            console.log(JSON.stringify({
                dataset: data.tag,
                scenario: scenario,
                samples: 50,
                warmups: 5,
                median_ms: samples[24],
                p95_ms: samples[47],
                direct_calculation_baseline_median_ms: calculationBaselines[24],
                direct_calculation_baseline_p95_ms: calculationBaselines[47],
                calculation_share: "separately timed direct-path baseline; not observed worker decomposition"
            }));
        });
    }
    function test_zoom_requested_frame_data() {
        return ChartOracle.datasets();
    }
    function test_zoom_requested_frame(data) {
        open(data.path, "analysis");
        const graph = ChartOracle.graph(chart), plot = ChartOracle.plot(chart), axis = object("chart.axis.x");
        verify(graph !== null && plot.width > 0, " S3 measurement reaches the real Graphs plot");
        const samples = [];
        stands(axis, " S3 the opened pattern comes to rest before its home range is read");
        const homeLeft = axis.min, homeRight = axis.max;
        const yAxis = object("chart.axis.y"), homeBottom = yAxis.min, homeTop = yAxis.max;
        for (let sample = 0; sample < 55; ++sample) {
            mouseClick(object("chart.toolbar.reset"));
            tryVerify(() => axis.min === homeLeft && axis.max === homeRight && yAxis.min === homeBottom && yAxis.max === homeTop, 5000, " O2 S3 reset reaches its endpoint before the next wheel target and timing start");
            const left = axis.min, span = axis.max - left;
            verify(ChartOracle.arm(appWindow, chart, 0, true, left + .05 * span, left + .85 * span), " O2 S3 observer expects independently derived pointer axis ranges");
            ChartOracle.start();
            mouseWheel(graph, plot.x + plot.width / 4, plot.y + plot.height / 2, 0, 120);
            tryVerify(() => ChartOracle.result().complete, 5000, " O2 S3 completion is the requested range in a synchronised swapped frame");
            if (sample >= 5)
                samples.push(ChartOracle.result().latency_ms);
        }
        samples.sort((a, b) => a - b);
        console.log(JSON.stringify({
            dataset: data.tag,
            scenario: "S3",
            samples: 50,
            warmups: 5,
            median_ms: samples[24],
            p95_ms: samples[47]
        }));
    }
}
