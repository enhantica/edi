import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiChartReference 1.0
import PatternPolishAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "MeasuredLoad.js" as MeasuredLoad
import "UiInteraction.js" as Ui
import "E04Review.js" as Review
import "RenderedTable.js" as Render
import "AdmissionChecks.js" as Admission

TestCase {
    id: test
    name: "SingleCrystalViews"
    when: windowShown
    property var appWindow
    property var originalTheme
    property var originalQuantity
    property var originalPointer
    property var legendButton: null
    SignalSpy {
        id: legendClicks
        target: test.legendButton
        signalName: "clicked"
    }
    property var liveChart: null
    property int liveFrames: 0
    property var initialFitWarnings: []
    property int transientWarnings: 0
    Connections {
        target: test.liveChart
        ignoreUnknownSignals: true
        function onRevisionChanged() {
            if (Session.hasProject && Session.project.fit.running) {
                test.liveFrames += 1;
                test.transientWarnings += test.newFitWarnings().length;
            }
        }
    }
    property var originalHover
    SignalSpy {
        id: recalculated
        signalName: "recalculated"
    }
    SignalSpy {
        id: loadSettlements
        signalName: "dataLoadSettled"
    }
    SignalSpy {
        id: optionsClosed
        signalName: "closed"
    }
    Component {
        id: application
        Main {}
    }
    function init() {
        originalTheme = Style.Colors.theme;
        originalQuantity = Preferences.singleCrystalQuantity;
        originalHover = Preferences.patternHoverShown;
        originalPointer = Preferences.patternPointerMode;
        if (originalPointer !== undefined)
            Preferences.patternPointerMode = "zoom";
        Preferences.singleCrystalQuantity = "f_squared";
        Preferences.patternHoverShown = true;
        appWindow = application.createObject(null);
        verify(appWindow !== null, "Single-crystal views must load the production Main window");
        appWindow.requestActivate();
        appWindow.width = 1280;
        appWindow.height = 720;
        verify(waitForRendering(appWindow.contentItem), "The production window must render before input");
    }
    function cleanup() {
        liveChart = null;
        recalculated.target = null;
        Session.closeProject();
        Probe.releaseScratchProjects();
        Preferences.singleCrystalQuantity = originalQuantity;
        Preferences.patternHoverShown = originalHover;
        if (originalPointer !== undefined)
            Preferences.patternPointerMode = originalPointer;
        Style.Colors.theme = originalTheme;
        if (appWindow)
            appWindow.destroy();
        appWindow = null;
    }
    function cellTexts(item) {
        return Render.cells(item).map(cell => Render.texts(cell).map(label => label.text).join(" ").trim());
    }
    function verifyChartCapture(name) {
        const capture = PatternProof.capture(appWindow, name);
        const api = appWindow.contentItem.GraphicsInfo.api;
        const desktopApi = Qt.platform.os === "osx" ? GraphicsInfo.Metal : GraphicsInfo.OpenGL;
        compare(api, Qt.platform.pluginName === "offscreen" ? GraphicsInfo.Software : desktopApi, "The chart capture uses the real renderer of its platform");
        verify(capture.saved, "The production window saves the rendered chart capture");
    }
    function matchesDisplayed(raw, value, tolerance) {
        if (typeof raw !== "string")
            return false;
        const superscripts = "⁺⁻⁰¹²³⁴⁵⁶⁷⁸⁹";
        const text = raw.replace(/−/g, "-").replace(/×10([⁺⁻⁰¹²³⁴⁵⁶⁷⁸⁹]+)$/, (_, exponent) => {
            return "e" + Array.from(exponent, character => "+-0123456789"[superscripts.indexOf(character)]).join("");
        });
        const match = text.match(/^([-+]?[0-9]+(?:\.[0-9]+)?)(?:[eE]([-+]?[0-9]+))?$/);
        if (!match)
            return false;
        const digits = (match[1].split(".")[1] || "").length;
        const rounding = 0.500001 * Math.pow(10, Number(match[2] || 0) - digits);
        return Math.abs(Number(text) - value) <= rounding + (tolerance || 0);
    }
    function test_chart_table_and_sidebar_data() {
        let cases = [];
        for (const name of ["sc-neut-cwl_pr2nio4_basic", "sc-neut-cwl_tbti_basic", "sc-neut-cwl_tbti_anisotropic-adp", "sc-neut-cwl_tbti_isotropic-extinction", "sc-neut-tof_taurine_basic"])
            for (const dark of [false, true])
                for (const page of ["experiment", "analysis"])
                    cases.push({
                        tag: name + "-" + (dark ? "dark" : "light") + "-" + page,
                        project: name,
                        dark: dark,
                        page: page
                    });
        return cases;
    }
    function test_chart_table_and_sidebar(data) {
        Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
        verify(Session.openProject(singleCrystalFixture("projects/" + data.project)), "Each independent single-crystal project must open in the real app: " + Session.lastError);
        tryCompare(Session.project, "calculating", false, 10000, "The single-crystal project must finish its normal calculation");
        Ui.click(test, Probe, appWindow, "appBar.tab." + data.page);
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1, 3000, "The selected workflow page must be in the real viewport");
        verify(waitForPolish(appWindow.contentItem, 3000), "The single-crystal view must finish layout");
        const reflections = Session.project.currentExperiment.singleCrystalReflections;
        const expected = Probe.rows(reflections);
        const inputs = JSON.parse(singleCrystalText("fullprof.json")).cases[data.project].input_rows;
        compare(expected.length, inputs.length, "The app model must retain all project reflections");
        for (let i = 0; i < expected.length; ++i) {
            compare([expected[i].h, expected[i].k, expected[i].l].join(" "), inputs[i].slice(0, 3).join(" "), "The app reflection model must preserve signed hkl order");
            compare(expected[i].intensityMeas, inputs[i][3], "The app reflection model must expose measured F squared exactly");
            compare(expected[i].intensityMeasSu, inputs[i][4], "The app reflection model must expose each standard uncertainty exactly");
            verify(Number.isFinite(expected[i].intensityCalc), "The app reflection model must carry each computed F squared");
        }
        const chart = selectComparison();
        const layer = Review.find(chart, "singleCrystal.points");
        verify(layer !== null, "The single-crystal chart must contain its rendered measured layer");
        const points = SettingsProof.points(layer);
        compare(points.length, expected.length, "Calculation on load must populate every reflection in the actual chart");
        for (let i = 0; i < points.length; ++i) {
            verify(Math.abs(points[i].x - expected[i].intensityCalc) < 1e-7 && Math.abs(points[i].y - inputs[i][3]) < 1e-7, "The labelled calculated and measured axes must place each reflection at its own values");
        }
        const graph = ChartOracle.graph(chart);
        verify(graph !== null, "The chart must expose its real Qt Graphs view");
        const series = Array.from(graph.seriesList).map(item => ({
                    points: ChartOracle.points(item)
                }));
        verify(series.some(s => s.points.length >= 2 && s.points[0].x !== s.points[s.points.length - 1].x && s.points.every(p => Math.abs(p.x - p.y) < 1e-9)), "The actual chart must draw the nonzero-length y equals x reference line");
        verify(/F² calc/.test(Ui.text(chart)) && /F² meas/.test(Ui.text(chart)), "The chart must label both axes with their plotted quantities");
        verify(!Ui.text(chart).includes("Not calculated yet"), "A complete single-crystal project must already be calculated on load");
        const initial = [layer.xMin, layer.xMax, layer.yMin, layer.yMax];
        const pointer = Review.find(chart, "singleCrystal.pointer");
        const reset = toolbarControl(chart, "reset");
        verify(pointer !== null && reset !== null && Ui.exposed(reset), "The scatter chart must expose the shared zoom surface and reset control");
        verify(waitForPolish(chart), "The chart pointer geometry must finish layout before a real drag");
        verify(Ui.exposed(pointer), "The actual chart pointer must be exposed before a zoom drag");
        mouseDrag(pointer, pointer.width * .2, pointer.height * .2, pointer.width * .3, pointer.height * .4, Qt.LeftButton, Qt.NoModifier, 20);
        tryVerify(() => layer.xMax - layer.xMin < initial[1] - initial[0], 2000, "A real drag must zoom the single-crystal plot");
        mouseClick(reset, reset.width / 2, reset.height / 2);
        tryVerify(() => [layer.xMin, layer.xMax, layer.yMin, layer.yMax].every((value, i) => Math.abs(value - initial[i]) < 1e-7), 2000, "Reset must restore both single-crystal axes after zoom");
        verify(Review.find(chart.parent.parent, "singleCrystal.reflections") === null, "The main chart area must leave the reflection table to the Experiment Extra sidebar");
        appWindow.update();
        verify(waitForRendering(chart), "Both themes and workflow pages must draw the single-crystal chart");
        verifyChartCapture("single-crystal-chart-" + data.tag);
        if (data.page === "analysis")
            return;
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        verify(!Ui.groupNames(Ui.page(appWindow)).includes("refln"), "The reflection group must not occupy the Basic tab");
        Ui.click(test, Probe, appWindow, "sideBar.tab.extras");
        tryVerify(() => Ui.groupNames(Ui.page(appWindow)).includes("refln"), 2000, "The Experiment Extra tab must expose its dedicated reflection group after its lazy content has entered the viewport");
        expand("group.refln");
        const reflectionGroup = Review.findGroup(Ui.page(appWindow), "group.refln");
        verify(reflectionGroup !== null, "The expanded reflection group must remain in the live Extra tab");
        const tables = Review.descendants(reflectionGroup).filter(item => item.visible && item.headerItem && typeof item.count === "number" && typeof item.itemAtIndex === "function");
        const table = tables.find(item => item.count === inputs.length && item.itemAtIndex(0));
        verify(table !== undefined, "The Extra reflection group must render the complete project row count");
        const headers = cellTexts(table.headerItem).map(text => text.toLowerCase().replace(/²/g, "2").replace(/θ/g, "theta").replace(/λ/g, "lambda").replace(/Å/gi, "a").replace(/[^a-z0-9]/g, ""));
        const columns = [headers.indexOf("h"), headers.indexOf("k"), headers.indexOf("l"), headers.findIndex(text => /f2.*meas/.test(text)), headers.findIndex(text => /^(su|sigma|uncertainty)$/.test(text)), headers.findIndex(text => /f2.*calc/.test(text)), headers.findIndex((text, index) => /residual|diff.*sigma/.test(text) || (text === "su" && index > headers.findIndex(t => /^(su|sigma|uncertainty)$/.test(t))))];
        verify(columns.every(index => index >= 0) && new Set(columns).size === 7, "The real reflection table must label its distinct h, k, l, measured, uncertainty, calculated and residual columns");
        const dColumn = headers.findIndex(text => text === "d" || text === "da");
        const wavelengthColumn = headers.findIndex(text => /wavelength|lambda/.test(text) && !text.includes("sin"));
        if (data.project.includes("tof"))
            verify(wavelengthColumn >= 0, "The TOF reflection table must include its per-reflection wavelength column");
        const sinColumn = headers.findIndex(text => /sin.*lambda|sinθ|sin/.test(text));
        verify(dColumn >= 0 && sinColumn >= 0, "The Extra table must include the reflection category's d-spacing and sin-theta-over-wavelength columns");
        for (const i of [0, Math.floor(expected.length / 2), expected.length - 1]) {
            table.positionViewAtIndex(i, ListView.Center);
            tryVerify(() => table.itemAtIndex(i) !== null, 2000, "Reflection table scrolling must instantiate the requested real row");
            const item = table.itemAtIndex(i);
            Ui.scrollIntoView(item);
            verify(waitForRendering(item), "The reflection row must be drawn before its text is checked");
            const cells = cellTexts(item);
            if (data.project.includes("tof"))
                verify(matchesDisplayed(cells[wavelengthColumn], inputs[i][5]), "The TOF reflection wavelength cell must retain the independent input value");
            verify(Number.isFinite(expected[i].dSpacing) && expected[i].dSpacing > 0, "Calculation on load must populate finite positive reflection d spacings");
            verify(matchesDisplayed(cells[dColumn], expected[i].dSpacing), "The rendered d-spacing column must show the calculated reflection value");
            verify(matchesDisplayed(cells[sinColumn], 1 / (2 * expected[i].dSpacing)), "The reflection columns must satisfy the independent Bragg relation sin-theta-over-wavelength equals one over two d");
            const values = inputs[i].slice(0, 5).concat([expected[i].intensityCalc, (inputs[i][3] - expected[i].intensityCalc) / inputs[i][4]]);
            for (let j = 0; j < values.length; ++j)
                verify(matchesDisplayed(cells[columns[j]], values[j]), "Every rendered reflection cell must match its own labelled quantity to its displayed precision");
        }
        const sortHeader = Render.cells(table.headerItem)[columns[3]];
        const endpoints = [Math.min(...inputs.map(row => row[3])), Math.max(...inputs.map(row => row[3]))];
        for (let click = 0; click < 2; ++click) {
            mouseClick(sortHeader, sortHeader.width / 2, sortHeader.height / 2);
            tryCompare(reflections, "sortRole", "intensityMeas", 2000, "Clicking the measured header sorts by measured intensity");
            tryCompare(reflections, "sortAscending", click === 0, 2000, "Clicking the same measured header again reverses sort direction");
            for (const [index, position, endpoint] of [
                [0, ListView.Beginning, endpoints[click]],
                [expected.length - 1, ListView.End, endpoints[1 - click]]
            ]) {
                table.positionViewAtIndex(index, position);
                tryVerify(() => {
                    const row = table.itemAtIndex(index);
                    return row !== null && Render.cells(row)[columns[3]] !== undefined;
                }, 2000, "Sorting must render each endpoint row");
                const row = table.itemAtIndex(index);
                const cell = Render.cells(row)[columns[3]];
                compare(Number(cell.full.replace("−", "-")), endpoint, "The sorted endpoint cell retains its exact measured intensity");
                const shown = cellTexts(row)[columns[3]];
                // ADR-0103 allows a fitted label to show fewer significant digits.
                verify(matchesDisplayed(shown, endpoint) ||
                       [2, 3, 4, 5, 6].some(digits => matchesDisplayed(shown, Number(endpoint.toPrecision(digits)))),
                       "The rendered endpoint label must show its measured intensity at an allowed precision");
            }
        }
        appWindow.update();
        verify(waitForRendering(appWindow.contentItem), "Both themes must reach a populated production frame");
        verifyChartCapture("single-crystal-" + data.tag);
        if (data.page === "experiment") {
            for (const tier of ["basic", "extras"]) {
                Ui.click(test, Probe, appWindow, "sideBar.tab." + tier);
                const groups = Ui.groupNames(Ui.page(appWindow));
                for (const forbidden of ["background", "peak", "peak_profile", "excluded_regions"])
                    verify(!groups.includes(forbidden), "Single-crystal sidebars must omit every powder-only group");
            }
            Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
            const basic = Ui.groupNames(Ui.page(appWindow));
            Ui.click(test, Probe, appWindow, "sideBar.tab.extras");
            verify(basic.concat(Ui.groupNames(Ui.page(appWindow))).includes("extinction"), "The Experiment sidebar must expose the single-crystal extinction group");
        }
    }
    function test_powder_view_unchanged_data() {
        return [
            {
                tag: "light-experiment",
                dark: false,
                page: "experiment"
            },
            {
                tag: "dark-experiment",
                dark: true,
                page: "experiment"
            },
            {
                tag: "light-analysis",
                dark: false,
                page: "analysis"
            },
            {
                tag: "dark-analysis",
                dark: true,
                page: "analysis"
            }
        ];
    }
    function test_powder_view_unchanged(data) {
        Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
        verify(Session.openProject(singleCrystalFixture("powder")), "The existing powder project must still open in the production app");
        tryCompare(Session.project, "calculating", false, 10000, "The powder control must finish its normal calculation");
        Ui.click(test, Probe, appWindow, "appBar.tab." + data.page);
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1, 3000, "The powder workflow page must reach the real viewport");
        const chart = Review.find(Ui.page(appWindow), "chart");
        verify(chart !== null && chart.visible, "Powder must retain its production pattern chart");
        const pin = JSON.parse(singleCrystalText("powder-regression.json")).intensity_calc;
        tryVerify(() => PatternProof.series(chart, "chart.series.calc").some(series => series.points.length === pin.length && series.points.every((point, i) => Math.abs(point.x - (20 + i * .8)) < 1e-7 && Math.abs(point.y - pin[i]) <= 1e-9 + Math.abs(pin[i]) * 1e-12)), 3000, "The actual powder curve must retain the pre-feature regression pin");
        if (data.page === "experiment") {
            let groups = [];
            for (const tier of ["basic", "extras"]) {
                Ui.click(test, Probe, appWindow, "sideBar.tab." + tier);
                groups = groups.concat(Ui.groupNames(Ui.page(appWindow)));
            }
            verify(groups.includes("background"), "The powder Experiment sidebar must retain its background group");
            verify(!groups.includes("extinction"), "Single-crystal extinction must not appear on the powder sidebar");
        }
        verify(waitForRendering(chart), "The unchanged powder curve must be rendered in both themes");
    }
    function initTestCase() {
        compare(Preferences.singleCrystalQuantity, "f_squared", "Fresh chart preferences must default to F squared before a test writes them");
        if (Preferences.patternPointerMode !== undefined)
            compare(Preferences.patternPointerMode, "zoom", "Fresh chart preferences must initially enable box zoom");
        compare(Preferences.patternHoverShown, true, "Fresh chart preferences must default to showing reflection tooltips");
    }
    function expand(name) {
        const group = Review.findGroup(Ui.page(appWindow), name);
        verify(group !== null, "The selected sidebar tab must own the requested category group");
        tryVerify(() => {
            Ui.scrollIntoView(group.titleArea);
            return Ui.exposed(group.titleArea);
        }, 2000, "The real category header must enter the sidebar viewport before expansion");
        verify(waitForPolish(appWindow.contentItem), "The scrolled category header must finish layout before input");
        if (group.collapsed) {
            const point = Ui.clickPoint(group.titleArea);
            mouseClick(group.titleArea, point.x, point.y);
        }
        tryCompare(group, "collapsed", false, 2000, "A real header click must expand the selected category");
        tryVerify(() => Math.abs(group.height - (group.titleArea.height + group.spacing + group.contentHeight + group.bottomPadding)) < .01, 2000, "The category must finish expanding before inspecting its contents");
        Ui.scrollIntoView(group.contentItem);
        verify(waitForPolish(appWindow.contentItem), "The expanded category content must finish layout before observation");
        return group;
    }
    function pageCases() {
        let cases = [];
        for (const theme of ["light", "dark"])
            for (const page of ["experiment", "analysis"])
                cases.push({
                    tag: theme + "-" + page,
                    dark: theme === "dark",
                    page: page
                });
        return cases;
    }
    function singleCrystalFixture(path) {
        return Probe.repoUrl("tests/fixtures/single_crystal/" + path);
    }
    function singleCrystalText(path) {
        return SettingsProof.text(Probe.repoUrl("tests/fixtures/single_crystal"), path);
    }
    function openSingleProject(data, location) {
        Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
        verify(Session.openProject(location || singleCrystalFixture("projects/sc-neut-cwl_tbti_basic")), "The independent single-crystal witness must open through the normal app loader: " + Session.lastError);
        tryVerify(() => !Session.project.calculating && Session.project.currentExperiment.singleCrystalReflections.calculatedShown, 10000, "Opening a complete single-crystal project must calculate before any user calculation request");
        Ui.click(test, Probe, appWindow, "appBar.tab." + data.page);
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1, 3000, "The requested chart page must enter the real viewport");
    }
    function openSingle(data, location) {
        openSingleProject(data, location);
        const chart = Review.find(Ui.page(appWindow), "singleCrystal.chart");
        verify(chart !== null && Ui.rendered(chart), "The selected workflow page must render its single-crystal chart");
        verify(waitForRendering(chart), "The populated single-crystal witness must reach a rendered frame");
        return chart;
    }
    function openComparison(data, location) {
        openSingleProject(data, location);
        return selectComparison();
    }
    function selectQuantity(chart, index) {
        const combo = toolbarControl(chart, "quantity");
        verify(combo !== null && Ui.exposed(combo), "The chart toolbar must expose the F squared or F selector");
        if (combo.currentIndex === index)
            return;
        mouseClick(combo, combo.width / 2, combo.height / 2);
        tryCompare(combo.popup, "opened", true, 2000, "A real pointer click must open the quantity choices");
        const list = combo.popup.contentItem;
        list.positionViewAtIndex(index, ListView.Contain);
        const delegate = list.itemAtIndex(index);
        verify(delegate !== null && delegate.enabled, "Both plotted quantities must be selectable through the actual popup");
        mouseClick(delegate, delegate.width / 2, delegate.height / 2);
        tryCompare(combo, "currentIndex", index, 2000, "Selecting the real popup row must change the plotted quantity");
        verify(waitForRendering(chart), "The quantity change must reach a rendered chart");
    }
    function test_toolbar_quantity_and_memory_data() {
        return pageCases();
    }
    function test_toolbar_quantity_and_memory(data) {
        const chart = openComparison(data);
        const combo = toolbarControl(chart, "quantity");
        const reset = toolbarControl(chart, "reset");
        const hover = toolbarControl(chart, "hover");
        verify(combo !== null && reset !== null && hover !== null, "The chart toolbar must offer quantity, tooltip and reset controls together");
        compare(combo.currentIndex, 0, "The single-crystal chart's initial quantity must be F squared");
        verify(/axes?:\s*F²/.test(combo.displayText), "The closed quantity selector must use the shared axis-colon-value form");
        const toolbar = Review.find(chart, "singleCrystal.toolbar");
        verify(toolbar !== null, "The comparison chart exposes its toolbar");
        const left = combo.mapToItem(toolbar, 0, 0), right = reset.mapToItem(toolbar, reset.width, 0);
        verify(Math.abs((left.x + right.x) / 2 - (toolbar.leftEdge + toolbar.rightEdge) / 2) <= 1, "The toolbar row is centred in its available span");
        verify(Math.abs(left.y - right.y) <= 1, "The selector and reset button share the toolbar row");
        selectQuantity(chart, 1);
        const model = Session.project.currentExperiment.singleCrystalReflections;
        const rows = JSON.parse(singleCrystalText("fullprof.json")).cases["sc-neut-cwl_tbti_basic"].input_rows;
        const layer = Review.find(chart, "singleCrystal.points");
        const points = SettingsProof.points(layer);
        compare(points.length, rows.length, "Switching to F must retain every positive measured reflection");
        for (let i = 0; i < rows.length; ++i) {
            const f = Math.sqrt(Math.max(0, rows[i][3])), sigma = rows[i][4] / (f + Math.sqrt(f * f + rows[i][4]));
            verify(Math.abs(points[i].y - f) < 1e-10, "The plotted measured F must equal the independent square root of the frozen measured F squared");
            verify(Math.abs(model.measuredFSu[i] - sigma) < 1e-10, "The F uncertainty must follow Xtal ADDREF conversion at the measured intensity and uncertainty");
            verify(Math.abs(points[i].x * points[i].x - model.calculated[i]) < 1e-7, "The plotted calculated F squared must recover the calculated F squared reflection value");
        }
        verify(/F calc/.test(Ui.text(chart)) && /F meas/.test(Ui.text(chart)), "Both axis titles must change to F with the selector");
        checkErrorBar(chart, layer, rows, true);
        Ui.click(test, Probe, appWindow, "appBar.tab." + (data.page === "experiment" ? "analysis" : "experiment"));
        const other = selectComparison();
        compare(toolbarControl(other, "quantity").currentIndex, 1, "The selected quantity must be shared by both chart pages");
        Session.closeProject();
        const reopened = openComparison(data);
        compare(toolbarControl(reopened, "quantity").currentIndex, 1, "Closing and reopening the project must retain the remembered F selection");
        selectQuantity(reopened, 0);
        verify(/F² calc/.test(Ui.text(reopened)), "Choosing F squared again must restore its chart labels");
        const restored = SettingsProof.points(Review.find(reopened, "singleCrystal.points"));
        verify(restored.every((point, i) => Math.abs(point.y - rows[i][3]) < 1e-7), "Choosing F squared again must restore every original measured value");
        checkErrorBar(reopened, Review.find(reopened, "singleCrystal.points"), rows, false);
    }
    function checkErrorBar(chart, layer, rows, amplitude, viewport = null) {
        // A large, isolated uncertainty in the frozen Tb data makes its bar observable in pixels.
        tryVerify(() => layer.width > 0 && layer.height > 0, 5000, "The chart must have its size before its bars are measured");
        const index = rows.findIndex(row => row[0] === 17 && row[1] === 3 && row[2] === 3);
        verify(index >= 0, "The independent Tb input must retain the wide uncertainty reflection");
        const point = SettingsProof.points(layer)[index];
        const sigma = amplitude ? rows[index][4] / (Math.sqrt(Math.max(0, rows[index][3])) + Math.sqrt(Math.max(0, rows[index][3]) + rows[index][4])) : rows[index][4];
        const x = (point.x - layer.xMin) / (layer.xMax - layer.xMin) * layer.width;
        const at = value => (1 - (value - layer.yMin) / (layer.yMax - layer.yMin)) * layer.height;
        const colour = layer.color;
        function ink(y) {
            for (let dx = -2; dx <= 2; ++dx) {
                const pixel = PatternProof.pixel(appWindow, layer, x + dx, y);
                if (Math.abs(pixel.r - colour.r) + Math.abs(pixel.g - colour.g) + Math.abs(pixel.b - colour.b) < 0.2)
                    return true;
            }
            return false;
        }
        verify(sigma / (layer.yMax - layer.yMin) * layer.height > 5, "The uncertainty witness must span enough pixels to distinguish a bar from a marker");
        tryVerify(() => {
            if (viewport !== null) {
                Ui.scrollIntoView(layer);
                for (const fraction of [-0.85, 0.85, 1.2]) {
                    const sample = layer.mapToItem(viewport, x, at(point.y + sigma * fraction));
                    if (sample.x < 0 || sample.x >= viewport.width || sample.y < 0 || sample.y >= viewport.height)
                        return false;
                }
            }
            return ink(at(point.y - sigma * 0.85)) && ink(at(point.y + sigma * 0.85));
        }, 5000, "The rendered measured bar must extend in both directions by its independently propagated uncertainty within the viewport");
        verify(!ink(at(point.y + sigma * 1.2)), "The rendered uncertainty bar must stop at its independent length");
    }
    function test_reflection_hover_and_shared_toggle_data() {
        return pageCases();
    }
    function test_reflection_hover_and_shared_toggle(data) {
        const reference = JSON.parse(singleCrystalText("fullprof.json")).cases["sc-neut-cwl_tbti_basic"];
        const inputs = reference.input_rows;
        const oracle = JSON.parse(singleCrystalText("hover.json"));
        const location = SettingsProof.copyProject(singleCrystalFixture("projects/sc-neut-cwl_tbti_basic"));
        verify(SettingsProof.write(location, "project.edi", "_edi.schema_version 3\n_su_format.rule " + oracle.rule + "\n"),
               "The scratch project declares the independent tooltip oracle's uncertainty rule");
        const chart = openComparison(data, location);
        compare(Session.project.suRule, oracle.rule, "The independent tooltip oracle must match the project's declared IUCr display rule");
        const layer = Review.find(chart, "singleCrystal.points");
        const pointer = Review.find(chart, "singleCrystal.pointer");
        verify(pointer !== null && Ui.exposed(pointer), "Hover acceptance must use the chart's actual pointer surface");
        const toggle = toolbarControl(chart, "hover");
        verify(toggle !== null && toggle.checked, "Single-crystal tooltips must share the initially enabled chart setting");
        for (const amplitude of [false, true]) {
            selectQuantity(chart, amplitude ? 1 : 0);
            tryVerify(() => SettingsProof.points(layer).length === inputs.length, 2000,
                      "The selected quantity must render every fixture reflection before hover input");
            const points = SettingsProof.points(layer);
            const index = oracle.index;
            const point = points[index], input = inputs[index];
            mouseMove(pointer, 1, 1);
            mouseMove(pointer, (point.x - layer.xMin) / (layer.xMax - layer.xMin) * pointer.width, (1 - (point.y - layer.yMin) / (layer.yMax - layer.yMin)) * pointer.height);
            tryVerify(() => Review.find(chart, "singleCrystal.hover") !== null, 2000, "Hovering an actual reflection must show its value tooltip");
            const tooltip = Review.find(chart, "singleCrystal.hover");
            const text = Ui.text(tooltip).replace(/<br\s*\/?\s*>/g, "\n").replace(/<[^>]*>/g, "").replace(/−/g, "-");
            verify(text.includes(input.slice(0, 3).join(" ")), "The reflection tooltip must identify its own signed h k l");
            const meas = text.match(/meas:\s*([-+\d.eE]+)\s*±\s*([-+\d.eE]+)/);
            const calc = text.match(/calc:\s*([-+\d.eE]+)/);
            verify(meas !== null && calc !== null, "A reflection hover must show measured value plus-or-minus uncertainty and calculated value");
            const shown = oracle.quantities[amplitude ? "f" : "f_squared"];
            compare(Number(meas[1]), shown.shown, "The tooltip's measured F squared or F must follow independent Decimal conversion and the project's IUCr rounding rule");
            compare(Number(meas[2]), shown.shown_su, "The tooltip's F squared or propagated F uncertainty must follow the independent IUCr display value");
            const independentCalc = reference.calculated_rows[index].f2_calc;
            const calcValue = amplitude ? Math.sqrt(independentCalc) : independentCalc;
            const printBudget = independentCalc * 1e-4 + 5.1e-5;
            verify(matchesDisplayed(calc[1], calcValue, amplitude ? printBudget / (2 * calcValue) : printBudget), "The tooltip's calculated value must belong to the hovered reflection in the selected quantity");
            verify(text.includes(amplitude ? "F meas:" : "F² meas:"), "The tooltip must name the currently selected quantity");
        }
        mouseClick(toggle, toggle.width / 2, toggle.height / 2);
        compare(Preferences.patternHoverShown, false, "The single-crystal tooltip button must update the shared remembered chart setting");
        mouseMove(pointer, 1, 1);
        tryVerify(() => Review.find(chart, "singleCrystal.hover") === null, 2000, "Disabling tooltips must suppress reflection hover content");
        verify(Session.openProject(singleCrystalFixture("powder")), "The shared-setting witness must open its powder control");
        Ui.click(test, Probe, appWindow, "appBar.tab." + data.page);
        Ui.click(test, Probe, appWindow, "mainArea.tab.pattern");
        const pattern = Ui.find(Ui.page(appWindow), "chart");
        verify(pattern !== null && pattern.shown, "The selected powder Pattern view is active");
        verify(waitForPolish(pattern), "The powder chart toolbar finishes layout before pointer input");
        let patternToggle = Ui.find(pattern, "chart.toolbar.hover");
        if (patternToggle === null || !Ui.exposed(patternToggle)) {
            Ui.click(test, Probe, appWindow, "chart.toolbar.more");
            const popup = findChild(pattern, "chart.toolbar.more.popup");
            verify(popup !== null, "The compact powder toolbar exposes its real overflow menu");
            tryCompare(popup, "opened", true, 2000, "Opening More reveals the powder toolbar's overflow actions");
            patternToggle = Ui.find(popup.contentItem, "chart.toolbar.hover.overflow");
        }
        verify(patternToggle !== null && Ui.exposed(patternToggle) && !patternToggle.checked,
               "The visible powder tooltip button reflects the saved disabled setting");
        const target = Ui.clickPoint(patternToggle);
        mouseClick(patternToggle, target.x, target.y, Qt.LeftButton, Qt.NoModifier, 20);
        if (Preferences.patternPointerMode !== undefined)
            compare(Preferences.patternPointerMode, "zoom", "Fresh chart preferences must initially enable box zoom");
        tryCompare(Preferences, "patternHoverShown", true, 2000, "The powder tooltip button updates the same remembered setting");
        const restored = openComparison(data);
        compare(toolbarControl(restored, "hover").checked, true, "Reopening single crystal must retain the tooltip choice made on the pattern chart");
    }
    function test_calculation_after_edits_and_extinction_labels_data() {
        return [
            {
                tag: "light",
                dark: false,
                page: "experiment"
            },
            {
                tag: "dark",
                dark: true,
                page: "experiment"
            }
        ];
    }
    function test_calculation_after_edits_and_extinction_labels(data) {
        const chart = openSingle(data, singleCrystalFixture("projects/sc-neut-cwl_tbti_isotropic-extinction"));
        const model = Session.project.currentExperiment.singleCrystalReflections;
        const before = Array.from(model.calculated);
        const scale = Session.project.currentExperiment.scale;
        recalculated.target = Session.project;
        recalculated.clear();
        scale.value *= 1.37;
        tryVerify(() => recalculated.count > 0 && !Session.project.calculating, 10000, "Editing a single-crystal parameter must automatically complete a new calculation");
        verify(model.calculated.every((value, i) => Math.abs(value - before[i] * 1.37) <= 1e-8 + Math.abs(value) * 1e-10), "Automatic recalculation after a scale edit must obey the independent linear-scale invariant");
        const plotted = SettingsProof.points(Review.find(chart, "singleCrystal.points"));
        verify(plotted.every((point, i) => Math.abs(point.x - model.calculated[i]) < 1e-7), "The real chart must display the new calculated values after an edit");
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        tryVerify(() => Ui.groupNames(Ui.page(appWindow)).includes("extinction"), 2000, "The Basic sidebar must finish loading the extinction category");
        const group = expand("group.extinction");
        verify(group !== null, "The expanded extinction group must remain in the live sidebar");
        const radius = Review.find(group, "extinction.domain_radius"), mosaic = Review.find(group, "extinction.mosaic_spread");
        const crystal = Review.find(group, "extinction.crystal_radius");
        verify(radius !== null && mosaic !== null && crystal !== null, "Mixed extinction must display separate path, domain and spread fields");
        verify(/domain radius/i.test(radius.label) && /mosaic spread/i.test(mosaic.label) && /crystal radius/i.test(crystal.label), "Extinction fields must use the owner-selected descriptive names");
        compare([radius, mosaic, crystal].map(field => field.units), ["μm", "rad⁻¹", "mm"], "Extinction units must distinguish domain micrometres, plain inverse radians and crystal millimetres");
        verify(!crystal.parameter.fittable && !crystal.parameter.free && Probe.rows(Session.project.parameters).some(row => row.category === "extinction" && row.name === "crystal_radius" && row.fitReason === "a descriptor, never fitted"), "Crystal radius must remain a fixed descriptor visible in the Analysis inputs");
        const experiment = Session.project.currentExperiment;
        const choices = [
            ["none", "None", []],
            ["becker-coppens-type-1", "Isotropic Becker-Coppens type I (analytical)", ["crystal_radius", "mosaic_spread"]],
            ["becker-coppens-type-2", "Isotropic Becker-Coppens type II (analytical)", ["crystal_radius", "domain_radius"]],
            ["becker-coppens-mixed", "Isotropic Becker-Coppens mixed (analytical)", ["crystal_radius", "domain_radius", "mosaic_spread"]],
            ["larson-isotropic", "Isotropic Larson (empirical)", ["coefficient"]],
            ["larson-anisotropic", "Anisotropic Larson (empirical)", ["coefficient_11", "coefficient_22", "coefficient_33", "coefficient_12", "coefficient_13", "coefficient_23"]]
        ];
        const options = Probe.rows(experiment.extinctionTypeOptions);
        compare(options.length, choices.length, "The extinction selector must offer exactly the owner-selected six types");
        for (const choice of choices) {
            const option = options.find(row => row.token === choice[0]);
            verify(option !== undefined, "Each supported extinction token must have an entry in the selector");
            compare(option.label, choice[1], "ADR-0049: extinction choices distinguish analytical and empirical models for " + choice[0]);
            tryVerify(() => !Session.project.calculating, 10000, "Changing extinction type must finish its normal calculation before the next choice");
            const selector = Review.find(group, "extinction.type");
            tryVerify(() => selector !== null && selector.enabled, 3000, "The extinction selector must be enabled between completed calculations");
            Ui.scrollIntoView(selector);
            verify(waitForPolish(appWindow.contentItem), "The extinction selector must finish layout before a real click");
            tryVerify(() => Ui.exposed(selector), 3000, "The extinction selector must enter the actual viewport before input");
            Ui.click(test, Probe, appWindow, "extinction.type");
            tryCompare(selector.popup, "opened", true, 2000, "A real click must open the extinction selector popup: " + choice[0]);
            const index = selector.options.indexOf(choice[0]);
            const list = selector.popup.contentItem;
            list.positionViewAtIndex(index, ListView.Contain);
            tryVerify(() => list.itemAtIndex(index) !== null, 2000, "The requested extinction type must have a rendered popup row");
            const item = list.itemAtIndex(index);
            mouseClick(item, item.width / 2, item.height / 2);
            tryCompare(experiment, "extinctionType", choice[0], 2000, "A real selector choice must update the selected extinction type");
            tryCompare(selector.popup, "visible", false, 2000, "A selected extinction popup must finish closing before the next real input");
            const names = Probe.rows(experiment.extinction).map(row => row.parameter.name).sort();
            compare(names.join(","), choice[2].slice().sort().join(","), "The app must expose only the chosen extinction type's fields");
        }
    }
    function test_fit_lowers_objective_and_reports_single_crystal_factors_data() {
        return [
            {
                tag: "light",
                dark: false,
                page: "analysis"
            },
            {
                tag: "dark",
                dark: true,
                page: "analysis"
            }
        ];
    }
    function test_fit_lowers_objective_and_reports_single_crystal_factors(data) {
        const location = SettingsProof.copyProject(singleCrystalFixture("projects/sc-neut-cwl_tbti_basic"));
        const source = SettingsProof.text(location, "experiments/experiment.edi");
        verify(source.includes("structure 3.653\n"), "The weighted fit witness must preserve the frozen FullProf input scale");
        verify(SettingsProof.write(location, "experiments/experiment.edi", source.replace("structure 3.653\n", "structure 3.653()\n")), "The disposable fit witness must declare only scale free at the actual FullProf page starting value");
        openSingle(data, location);
        const reference = JSON.parse(singleCrystalText("fullprof.json")).cases["sc-neut-cwl_tbti_basic"];
        const rows = reference.input_rows;
        const basis = reference.calculated_rows.map(row => row.f2_calc / 3.653);
        const expectedScale = rows.reduce((sum, row, i) => sum + basis[i] * row[3] / (row[4] * row[4]), 0) / rows.reduce((sum, row, i) => sum + Math.pow(basis[i] / row[4], 2), 0);
        const expectedChi = rows.reduce((sum, row, i) => sum + Math.pow((row[3] - expectedScale * basis[i]) / row[4], 2), 0) / (rows.length - 1);
        const model = Session.project.currentExperiment.singleCrystalReflections;
        const before = rows.reduce((sum, row, i) => sum + Math.pow((row[3] - model.calculated[i]) / row[4], 2), 0) / (rows.length - 1);
        const scale = Session.project.currentExperiment.scale;
        verify(scale.free, "The normal app fit must see the authored free scale parameter");
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        const start = Ui.control(Probe, appWindow, "statusBar.fit.button");
        verify(start !== null && start.clickable, "A measured single-crystal project with a free parameter must enable Start fitting");
        Ui.scrollIntoView(start);
        verify(waitForPolish(appWindow.contentItem), "The real Start fitting action must finish layout before input");
        const target = Ui.clickPoint(start);
        verify(target !== null, "The real fitting button must be reachable through the sidebar viewport");
        mouseClick(start, target.x, target.y);
        const dialog = findChild(appWindow, "fit.results");
        tryVerify(() => dialog !== null && dialog.opened && !Session.project.fit.running, 15000, "Start fitting must finish and open its real result dialog");
        const chi = rows.reduce((sum, row, i) => sum + Math.pow((row[3] - model.calculated[i]) / row[4], 2), 0) / (rows.length - 1);
        verify(chi < before, "The app fit must lower the independently calculated reflection objective");
        const columns = ["R(F²)", "wR(F²)", "Rint", "Rsigma", "Merge", "Measured", "Unique", "Used", "Excluded", "Absent"];
        const table = Review.find(dialog.contentItem, "fit.results.agreement");
        tryVerify(() => table !== null && table.count === 1 && table.headerItem !== null && table.itemAtIndex(0) !== null, 2000, "The actual agreement table must render the fitted single-crystal dataset row and header");
        compare(dialog.factorColumns.length, columns.length, "The agreement table must contain the two F-squared factors and the reflection admission columns");
        for (const [index, label] of columns.entries()) {
            const header = Review.find(table.headerItem, "fit.results.agreement.header." + index);
            verify(header !== null && header.visible, "The agreement table must render the header for " + label);
            compare(header.text.replace(/<[^>]*>/g, ""), label, "Each agreement and admission header must label its own column");
        }
        const row = table.itemAtIndex(0);
        const rCell = Review.find(row, "fit.results.agreement.value.0.0");
        const wrCell = Review.find(row, "fit.results.agreement.value.0.1");
        verify(rCell !== null && rCell.visible && wrCell !== null && wrCell.visible, "The fitted row must render a cell under each F-squared factor");
        const calc = Array.from(model.calculated);
        const r = 100 * rows.reduce((sum, row, i) => sum + Math.abs(row[3] - calc[i]), 0) / rows.reduce((sum, row) => sum + Math.abs(row[3]), 0);
        const wr = 100 * Math.sqrt(rows.reduce((sum, row, i) => sum + Math.pow((row[3] - calc[i]) / row[4], 2), 0) / rows.reduce((sum, row) => sum + Math.pow(row[3] / row[4], 2), 0));
        verify(matchesDisplayed(rCell.text, r) && matchesDisplayed(wrCell.text, wr), "Rendered R-F-squared and weighted-R-F-squared percentages must match independent residual formulas");
        for (const label of Render.texts(dialog.contentItem))
            verify(label.truncated !== true && !label.text.includes("…"), "The real fit-results dialog must show complete names without truncation");
        verify(matchesDisplayed(Session.project.fit.results.text(3, "value"), chi), "The actual fit result summary must report the independently calculated reduced chi square");
        verify(Math.abs(scale.value - expectedScale) <= Math.abs(expectedScale) * 2e-4 + 2e-5, "The app's fit must reach the independent FullProf-based weighted scale optimum; actual=" + scale.value + ", expected=" + expectedScale);
        verify(chi < before && Math.abs(chi - expectedChi) <= expectedChi * 3e-4 + .002, "The app fit must lower reduced chi square to the independent all-reflection optimum");
    }

    function test_result_structure_names_are_complete_data() {
        return [
            {
                tag: "light",
                dark: false
            },
            {
                tag: "dark",
                dark: true
            }
        ];
    }
    function test_result_structure_names_are_complete(data) {
        Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
        const location = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/fit_tables/five"));
        const longName = "Tb2Ti2O7_oxygen_displacement_structure";
        const original = SettingsProof.text(location, "structures/ncaf.edi");
        verify(original.startsWith("data_ncaf\n"), "The saved powder fit must carry its independent structure block name");
        verify(SettingsProof.write(location, "structures/ncaf.edi", original.replace("data_ncaf\n", "data_" + longName + "\n")), "The disposable saved result must supply an unambiguously long structure name");
        // Update the link tokens in every frozen dataset without changing any measured or calculated number.
        for (const file of ["wish_1_10.edi", "wish_2_9.edi", "wish_3_8.edi", "wish_4_7.edi", "wish_5_6.edi"]) {
            const text = SettingsProof.text(location, "experiments/" + file);
            verify(text.includes("ncaf "), "Every frozen dataset must carry its declared structure link");
            verify(SettingsProof.write(location, "experiments/" + file, text.replace(/\bncaf /g, longName + " ")), "Each saved result dataset must retain its link to the authored long structure name");
        }
        const analysis = SettingsProof.text(location, "analysis/analysis.edi");
        verify(analysis.includes(" ncaf "), "The frozen saved fit must retain its structure-specific agreement rows");
        verify(SettingsProof.write(location, "analysis/analysis.edi", analysis.replace(/ ncaf /g, " " + longName + " ")), "The saved agreement rows must use the authored structure name while retaining all factor values");
        verify(Session.openProject(location), "The saved fit with a long structure name must open normally: " + Session.lastError);
        tryCompare(Session.project, "calculating", false, 10000, "The saved-name witness must finish loading before result inspection");
        const dialog = findChild(appWindow, "fit.results");
        verify(dialog !== null, "The real fit result dialog must exist for a saved fit");
        dialog.open();
        tryCompare(dialog, "opened", true, 3000, "The actual saved fit result dialog must open");
        verify(waitForPolish(dialog.contentItem), "Long-name result headers must finish layout before measuring truncation");
        // A phase factor's header marks its structure by icon and keeps the name in the header's tooltip (the owner,
        // 2026-12-11).
        const icons = [];
        for (let index = 0; index < dialog.factorColumns.length; ++index) {
            const icon = findChild(dialog.contentItem, "fit.results.agreement.structure." + index);
            if (icon !== null && icon.visible)
                icons.push(icon);
        }
        verify(icons.length >= 2, "The saved fit must mark both structure-specific agreement factors");
        for (const icon of icons) {
            const header = icon.parent.parent;
            compare(header.toolTip.split("\n")[0], longName, "Every structure header must retain the complete authored name");
            verify(Ui.rendered(icon), "The structure icon must remain inside the actual dialog viewport");
        }
    }
    function toolbarControl(chart, name) {
        return Review.find(chart, "singleCrystal.toolbar." + name) || Review.find(chart, "chart.toolbar." + name);
    }
    function selectComparison() {
        Ui.click(test, Probe, appWindow, "mainArea.tab.measCalc");
        let chart = null;
        tryVerify(() => {
            chart = Review.find(Ui.page(appWindow), "singleCrystal.measCalc");
            return chart !== null && chart.shown && Ui.rendered(chart);
        }, 3000, "The Meas vs calc tab must render its own single-crystal chart");
        appWindow.update();
        verify(waitForRendering(chart), "The selected Meas vs calc chart must reach a rendered frame");
        return chart;
    }
    function test_zoom_selection_and_shared_pointer_modes_data() {
        return pageCases();
    }
    function test_zoom_selection_and_shared_pointer_modes(data) {
        openSingleProject(data);
        const chart = selectComparison();
        const pan = toolbarControl(chart, "pan"), zoom = toolbarControl(chart, "zoom"), reset = toolbarControl(chart, "reset");
        verify(pan !== null && zoom !== null && reset !== null && Ui.exposed(pan) && Ui.exposed(zoom), "The single-crystal chart must expose working move, box zoom and reset buttons as the pattern chart does");
        compare(Preferences.patternPointerMode, "zoom", "The single-crystal chart must expose the shared remembered pointer setting");
        verify(zoom.checked && !pan.checked, "The shared initial chart pointer mode must enable box zoom and exclude move");
        const layer = Review.find(chart, "singleCrystal.points");
        const pointer = Review.find(chart, "singleCrystal.pointer");
        verify(pointer !== null && Ui.exposed(pointer), "The zoom and move acceptance must reach the exposed Meas vs calc pointer surface");
        verify(waitForPolish(chart), "The chart's pointer and axis geometry must settle before a box gesture");
        const initial = [layer.xMin, layer.xMax, layer.yMin, layer.yMax];
        const x0 = Math.round(pointer.width * .17), x1 = Math.round(pointer.width * .61);
        const y0 = Math.round(pointer.height * .23), y1 = Math.round(pointer.height * .77);
        const edgeY = (y0 + y1) / 2;
        const before = PatternProof.pixel(appWindow, pointer, x0, edgeY);
        let box = null;
        mousePress(pointer, x0, y0, Qt.LeftButton, Qt.NoModifier, 20);
        try {
            verify(pointer.pressed, "A real left press must grab the single-crystal box-zoom surface");
            mouseMove(pointer, x1, y1, 20);
            box = Review.find(chart, "singleCrystal.zoom.box");
            verify(box !== null && Ui.rendered(box), "A box-zoom drag must display a real selection rectangle before release");
            const corner = box.mapToItem(pointer, 0, 0);
            verify(Math.abs(corner.x - x0) <= 1 && Math.abs(corner.y - y0) <= 1 && Math.abs(box.width - (x1 - x0)) <= 1 && Math.abs(box.height - (y1 - y0)) <= 1, "The visible selection rectangle must follow the actual pointer endpoints in both dimensions");
            verify(box.border.width > 0 && box.opacity > 0 && box.border.color.a > 0, "The selection rectangle must have a visible border as the pattern chart does");
            appWindow.update();
            verify(waitForRendering(chart), "The held selection rectangle must reach a rendered frame before release");
            const after = PatternProof.pixel(appWindow, pointer, x0, edgeY);
            verify(Math.abs(after.r - before.r) + Math.abs(after.g - before.g) + Math.abs(after.b - before.b) > .02, "The box border must change actual rendered pixels while the pointer is held down");
            verifyChartCapture("single-crystal-selection-" + data.tag);
        } finally {
            mouseRelease(pointer, x1, y1, Qt.LeftButton, Qt.NoModifier, 20);
        }
        tryVerify(() => !box.visible, 2000, "Releasing a box zoom must hide its selection rectangle");
        const expected = [initial[0] + x0 / pointer.width * (initial[1] - initial[0]), initial[0] + x1 / pointer.width * (initial[1] - initial[0]), initial[3] - y1 / pointer.height * (initial[3] - initial[2]), initial[3] - y0 / pointer.height * (initial[3] - initial[2])];
        const chartBounds = () => [layer.xMin, layer.xMax, layer.yMin, layer.yMax];
        const zoomSettled = () => chart.zoom.length === 4 && chartBounds().every((value, i) => value === chart.zoom[i]);
        const zoomMatches = () => chartBounds().every((value, i) => Math.abs(value - expected[i]) < 1e-6 * Math.max(1, Math.abs(expected[i])));
        try {
            tryVerify(() => zoomSettled() && zoomMatches(), 2000, "Box zoom settles at the independently mapped coordinate intervals");
        } finally {
            if (!zoomMatches())
                console.info("Box zoom y bounds expected [" + expected.slice(2).join(", ")
                             + "], observed [" + chartBounds().slice(2).join(", ") + "]");
        }
        mouseClick(pan, pan.width / 2, pan.height / 2);
        tryVerify(() => pan.checked && !zoom.checked, 2000, "Selecting move must enable pan and turn box zoom off");
        compare(Preferences.patternPointerMode, "pan", "The single-crystal move button must write the shared remembered chart pointer mode");
        tryVerify(() => zoomSettled() && zoomMatches(), 2000,
                  "The selected zoom is still fully drawn after switching from box zoom to move");
        const [left, right, bottom, top] = Array.from(chart.zoom);
        const span = right - left;
        const from = Math.round(pointer.width * .45), to = Math.round(pointer.width * .58);
        const y = Math.round(pointer.height / 2);
        mousePress(pointer, from, y, Qt.LeftButton, Qt.NoModifier, 20);
        try {
            mouseMove(pointer, to, y, 20);
            verify(!box.visible, "Moving the plot must not display the box-zoom selection rectangle");
        } finally {
            mouseRelease(pointer, to, y, Qt.LeftButton, Qt.NoModifier, 20);
        }
        const shift = (to - from) / pointer.width * span;
        tryVerify(() => zoomSettled() && Math.abs(layer.xMin - (left - shift)) < 1e-6 * Math.max(1, span) && Math.abs((layer.xMax - layer.xMin) - span) < 1e-6 * Math.max(1, span), 2000, "A rightward move must translate the x interval left by its independent pointer-distance conversion without zooming");
        verify(Math.abs(layer.yMin - bottom) < 1e-6 && Math.abs(layer.yMax - top) < 1e-6,
               "A horizontal move must retain the selected y interval. Expected [" + bottom + ", " + top
               + "], got [" + layer.yMin + ", " + layer.yMax + "]");
        mouseClick(reset, reset.width / 2, reset.height / 2);
        tryVerify(() => [layer.xMin, layer.xMax, layer.yMin, layer.yMax].every((value, i) => Math.abs(value - initial[i]) < 1e-6), 2000, "Reset must restore the full single-crystal axes after box zoom and move");
        verify(Session.openProject(singleCrystalFixture("powder")), "The pointer-mode parity control must open the unchanged powder project");
        Ui.click(test, Probe, appWindow, "appBar.tab." + data.page);
        Ui.click(test, Probe, appWindow, "mainArea.tab.pattern");
        const pattern = Review.find(Ui.page(appWindow), "chart");
        const patternPan = Review.find(pattern, "chart.toolbar.pan"), patternZoom = Review.find(pattern, "chart.toolbar.zoom");
        verify(patternPan !== null && patternZoom !== null && patternPan.checked && !patternZoom.checked, "The pattern chart must restore the move mode selected on the single-crystal chart");
        Ui.click(test, Probe, appWindow, patternZoom.objectName, true);
        tryVerify(() => patternZoom.checked && !patternPan.checked && Preferences.patternPointerMode === "zoom", 2000,
                  "The visible pattern Zoom button selects zoom and updates the same saved pointer setting");
        openSingleProject(data);
        const reopened = selectComparison();
        verify(toolbarControl(reopened, "zoom").checked && !toolbarControl(reopened, "pan").checked, "Reopening single crystal must restore the box-zoom mode selected on the pattern chart");
    }
    function exampleRows(compound) {
        Session.examples.searchText = "";
        Session.examples.filterValue = "";
        return Probe.rows(Session.examples).filter(row => row.exampleId.toLowerCase().includes(compound)
                    && Session.examples.propertyValues(row.exampleId, "purpose").includes("refinement"));
    }
    function newFitWarnings() {
        return Probe.rows(Session.loadWarnings).map(row => row.message).filter(text => /adp_not_positive_definite|constraint_range|outside.*range/i.test(text) && !initialFitWarnings.includes(text));
    }
    function openCompoundExample(compound) {
        const home = Ui.control(Probe, appWindow, "appBar.tab.home");
        verify(home && home.enabled, "The example opens from the real Home tab");
        if (!home.checked)
            Ui.click(test, Probe, appWindow, "appBar.tab.home", true);
        Ui.click(test, Probe, appWindow, "home.start", true);
        tryVerify(() => Ui.control(Probe, appWindow, "appBar.tab.project")?.checked, 5000,
                  "The Start button selects the Project tab");
        Ui.waitForWorkflowPage(test, appWindow);
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        expand("group.examples");
        const rows = exampleRows(compound);
        compare(rows.length, 1, "The app example catalogue must offer exactly one fitting exercise per single-crystal compound");
        compare(rows[0].exampleId, compound === "tb2ti2o7" ? "sc-neut-cwl_tb2ti2o7-heidi" : "sc-neut-cwl_pr2nio4-5c2",
                "Each FullProf-based exercise must open its measured-data example");
        const expected = compound === "tb2ti2o7" ? "HEiDi @ MLZ (FRM II)" : "5C2 @ LLB";
        compare(rows[0].origin, expected, "The compound's app example must display the owner-selected instrument and facility label");
        // One row is left, which cannot move while the rows above it take their heights.
        Session.examples.searchText = rows[0].exampleId;
        const index = Probe.rows(Session.examples).findIndex(row => row.exampleId === rows[0].exampleId);
        verify(index >= 0, "Searching for the compound's example keeps its row");
        const list = Review.find(Ui.page(appWindow), "examples.list");
        verify(list !== null, "The actual example catalogue must expose its rendered list");
        list.positionViewAtIndex(index, ListView.Contain);
        list.forceLayout();
        tryVerify(() => list.itemAtIndex(index) !== null, 2000, "The selected compound example must materialize its own real row");
        Ui.scrollIntoView(list.itemAtIndex(index));
        Ui.click(test, Probe, appWindow, "examples.open." + rows[0].exampleId);
        tryVerify(() => Session.hasProject && Session.openedExample === rows[0].exampleId, 3000, "Clicking the compound's real example row must open that fitting exercise");
        tryVerify(() => !Session.project.calculating && Session.project.currentExperiment.singleCrystalReflections.calculatedShown, 10000, "The compound fitting exercise must calculate automatically after it opens");
        return Session.project;
    }
    function test_chart_follows_a_running_fit() {
        Style.Colors.theme = Style.Colors.LightTheme;
        Ui.click(test, Probe, appWindow, "appBar.tab.home");
        Ui.click(test, Probe, appWindow, "home.start");
        verify(Session.openProject(SettingsProof.copyProject(ExampleRoots.fixedUrl("sc-neut-tof_taurine-senju/project"))),
               "The fixed taurine project must open");
        const project = Session.project;
        tryVerify(() => !project.calculating && project.currentExperiment.singleCrystalReflections.calculatedShown, 20000, "The taurine example must calculate after it opens");
        // A start well away from the solution: a fit of a few steps can end before its first picture is drawn.
        const moved = Probe.rows(project.currentStructure.atomSites).filter(atom => atom.fractX.free);
        verify(moved.length > 0, "The taurine example must have free coordinates");
        moved.forEach((atom, i) => {
            for (const coordinate of [atom.fractX, atom.fractY, atom.fractZ])
                if (coordinate.free)
                    coordinate.value += i % 2 ? 0.05 : -0.05;
        });
        tryVerify(() => !project.calculating, 20000, "The changed start must be calculated before the fit");
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        liveChart = Review.find(Ui.page(appWindow), "singleCrystal.chart");
        verify(liveChart !== null, "The Analysis page must show the single-crystal chart");
        const calculated = () => SettingsProof.points(Review.find(liveChart, "singleCrystal.points")).map(point => point.x);
        const before = calculated();
        let during = null;
        liveFrames = 0;
        transientWarnings = 0;
        initialFitWarnings = Probe.rows(Session.loadWarnings).map(row => row.message);
        project.fit.patternUpdates = 1;
        Ui.click(test, Probe, appWindow, "statusBar.fit.button");
        tryVerify(() => {
            if (during === null && project.fit.running && liveFrames > 0)
                during = calculated();
            return liveFrames > 0 && !project.fit.running;
        }, 40000, "The chart must get new values while the fit runs, and the fit must end");
        verify(during !== null && during.length === before.length && during.some((value, i) => value !== before[i]), "The points in the chart must move while the fit still runs");
        compare(transientWarnings, 0, "Intermediate fit trials must post no new tensor or range warnings to Messages");
    }
    function test_two_compound_fitting_examples_data() {
        let cases = [];
        for (const compound of ["tb2ti2o7", "pr2nio4"])
            for (const dark of [false, true])
                cases.push({
                    tag: compound + "-" + (dark ? "dark" : "light"),
                    compound: compound,
                    dark: dark
                });
        return cases;
    }
    function test_two_compound_fitting_examples(data) {
        Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
        const project = openCompoundExample(data.compound);
        const experiment = project.currentExperiment;
        const oracle = JSON.parse(singleCrystalText("example-fits.json")).cases[data.compound === "tb2ti2o7" ? "tb2ti2o7_becker_coppens" : "pr2nio4_none"];
        verify(data.compound !== "pr2nio4" || ["5c2", "llb_5c2"].includes(experiment.name), "The Pr2NiO4 experiment datablock must be named for its 5C2 instrument");
        const tensors = Probe.rows(project.currentStructure.atomSiteAdps);
        if (data.compound === "pr2nio4")
            verify(!Probe.rows(Session.loadWarnings).some(row => /adp_not_positive_definite/.test(row.message)), "Zero displacement tensors must not warn when the example loads");
        verify(tensors.length > 0 && tensors.every(row => row.adpType === (data.compound === "pr2nio4" ? (row.label === "Od" ? "Biso" : "Bani") : "Uani")), "The compound examples must use the owner-selected Pr Bani with Od Biso and Tb Uani representations");
        if (data.compound === "pr2nio4")
            verify(Probe.rows(project.currentStructure.atomSites).every(row => row.adpIso.value === 0), "The Pr fitting exercise starts its displacement tensors and Od Biso at zero");
        for (const tensor of tensors.filter(row => row.adpType !== "Biso")) {
            const cell = project.currentStructure.cell;
            verify([cell.angleAlpha.value, cell.angleBeta.value, cell.angleGamma.value].every(value => Math.abs(value - 90) < 1e-10), "The orthogonal FullProf example cells must retain the metric used by the independent beta-to-U conversion");
            const lengths = [cell.lengthA.value, cell.lengthB.value, cell.lengthC.value];
            const u = ["11", "22", "33", "12", "13", "23"].map((component, i) => {
                const value = tensor["ani" + component].value;
                const a = Number(component[0]) - 1, b = Number(component[1]) - 1;
                return tensor.adpType === "Uani" ? value : tensor.adpType === "Bani" ? value / (8 * Math.PI * Math.PI) : value * lengths[a] * lengths[b] / (2 * Math.PI * Math.PI);
            });
            verify(u.slice(0, 3).every(value => Number.isFinite(value) && (data.compound === "pr2nio4" ? value === 0 : value > 0)), "Initial tensors must follow the zero Pr and positive Tb starts");
            const fittedDiagonal = oracle.parameters.filter(item => item.atom === tensor.label && item.kind === "beta" && ["11", "22", "33"].includes(item.component));
            verify(fittedDiagonal.every(item => {
                const axis = Number(item.component[0]) - 1;
                return u[axis] < item.value * lengths[axis] * lengths[axis] / (2 * Math.PI * Math.PI);
            }), "Initial isotropic-equivalent displacements must be smaller than the independent FullProf fitted diagonals");
            verify(Math.max(...u.slice(0, 3)) - Math.min(...u.slice(0, 3)) < 1e-10 && u.slice(3).every(value => Math.abs(value) < 1e-12), "Initial anisotropic tensors must be isotropic-equivalent in Cartesian U, including non-cubic cells");
        }
        const extinction = Probe.rows(experiment.extinction).map(row => row.parameter);
        verify((data.compound === "pr2nio4" ? experiment.extinctionType === "none" && extinction.length === 0 : extinction.length === 3 && extinction.some(item => item.value === 0) && extinction.filter(item => item.free).length === 2), "The fitting exercise must start Pr extinction off and Tb domain radius and mosaic spread free with a fixed crystal size");
        const parameters = Probe.rows(project.parameters);
        verify(parameters.some(row => row.category === "atom_site_aniso" && row.free) && parameters.some(row => row.category === "atom_site" && row.name.startsWith("fract_") && row.free), "The compound exercise must leave independent displacement and coordinate parameters free");
        verify(oracle.parameters.some(item => item.kind === "coordinate") && oracle.parameters.some(item => item.kind === "beta"), "The independent FullProf oracle must include fitted coordinates and the matching ADP representation with uncertainties");
        const atoms = Probe.rows(project.currentStructure.atomSites);
        verify(oracle.parameters.filter(item => item.kind === "coordinate").some(item => Math.abs(atoms.find(atom => atom.label === item.atom)["fract" + item.component.toUpperCase()].value - item.value) > item.su), "The app example's initial coordinates must be perturbed beyond the independent FullProf uncertainty");
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        liveChart = Review.find(Ui.page(appWindow), "singleCrystal.chart");
        liveFrames = 0;
        transientWarnings = 0;
        initialFitWarnings = Probe.rows(Session.loadWarnings).map(row => row.message);
        project.fit.patternUpdates = 1;
        const start = Ui.control(Probe, appWindow, "statusBar.fit.button");
        verify(start !== null && start.clickable, "The loaded compound exercise must enable the real Start fitting action");
        Ui.scrollIntoView(start);
        verify(waitForPolish(appWindow.contentItem), "The compound fit action must finish layout before input");
        const point = Ui.clickPoint(start);
        verify(point !== null, "The compound's real fit action must be in the visible sidebar");
        mouseClick(start, point.x, point.y);
        const dialog = findChild(appWindow, "fit.results");
        tryVerify(() => dialog !== null && dialog.opened && !project.fit.running, 30000, "The compound's normal app fit must finish and display results");
        // This fit can end before its first picture is drawn, so test_chart_follows_a_running_fit asks for the pictures.
        compare(transientWarnings, 0, "Intermediate fit trials must post no new tensor or range warnings to Messages");
        compare(newFitWarnings().length, 0, "The fit must leave no new tensor or range warnings in Messages");
        const fittedAtoms = Probe.rows(project.currentStructure.atomSites);
        const fittedTensors = Probe.rows(project.currentStructure.atomSiteAdps);
        for (const target of oracle.parameters) {
            let value;
            if (target.kind === "scale")
                value = experiment.scale.value;
            else if (target.kind === "coordinate")
                value = fittedAtoms.find(atom => atom.label === target.atom)["fract" + target.component.toUpperCase()].value;
            else if (target.kind === "Biso")
                value = fittedAtoms.find(atom => atom.label === target.atom).adpIso.value;
            else {
                const tensor = fittedTensors.find(row => row.label === target.atom);
                value = tensor["ani" + target.component].value;
                const cell = project.currentStructure.cell;
                const lengths = [cell.lengthA.value, cell.lengthB.value, cell.lengthC.value];
                const a = Number(target.component[0]) - 1, b = Number(target.component[1]) - 1;
                if (tensor.adpType === "Uani")
                    value *= 2 * Math.PI * Math.PI / (lengths[a] * lengths[b]);
                else if (tensor.adpType === "Bani")
                    value /= 4 * lengths[a] * lengths[b];
            }
            verify(Number.isFinite(value) && Math.abs(value - target.value) <= target.su + (target.kind === "coordinate" ? 5e-6 : target.kind === "beta" ? 5e-6 : 5e-7 * oracle.scale_factor), "The compound app fit must reach each independent FullProf coordinate, ADP and scale value within its printed uncertainty; atom=" + (target.atom || "scale") + ", component=" + (target.component || "") + ", actual=" + value + ", expected=" + target.value + ", su=" + target.su);
        }
    }
    function chooseTypeToken(dialog, axis, token) {
        const box = Ui.experimentTypeField(test, dialog, axis);
        verify(box !== null && box.enabled, "A type selector with an available alternative must allow choice before measured data");
        Ui.scrollIntoView(box);
        verify(waitForPolish(appWindow.contentItem), "The type selector must finish layout before real input");
        const index = box.options.indexOf(token);
        verify(index >= 0, "The type selector must offer the requested supported token");
        const point = Ui.clickPoint(box);
        verify(point !== null, "The experiment dialog exposes a real pointer target for " + axis);
        mouseClick(box, point.x, point.y);
        tryCompare(box.popup, "opened", true, 2000, "A real pointer click must open the experiment type choices");
        const list = box.popup.contentItem;
        list.positionViewAtIndex(index, ListView.Contain);
        tryVerify(() => list.itemAtIndex(index) !== null && list.itemAtIndex(index).enabled, 2000, "The actual popup must render the requested experiment type choice");
        const item = list.itemAtIndex(index);
        mouseClick(item, item.width / 2, item.height / 2);
        tryCompare(box.popup, "visible", false, 2000, "The real choice popup must close before the next pointer input");
    }
    function verifyUnavailableTypeChoice(control) {
        Ui.scrollIntoView(control);
        mouseMove(control, control.width / 2, control.height / 2);
        const reason = "No other value is available for this experiment type";
        tryVerify(() => SettingsProof.tooltipObjects(control).some(tip => tip.visible && tip.text === reason), 3000,
                  "ADR-0054: hovering the disabled single-choice selector explains that it has no alternative");
    }
    function loadReflections(start, essentials, wavelengthText) {
        const project = Session.project;
        const askOptions = Preferences.askDataLoadOptions;
        loadSettlements.target = project;
        loadSettlements.clear();
        Preferences.askDataLoadOptions = true;
        try {
            start();
            const loadId = project.startedDataLoad();
            verify(loadId > 0, "ADR-0110: the reflection action starts a numbered measured-data load");

            const options = findChild(appWindow, "dataLoad.options");
            verify(options !== null, "ADR-0126: the main window owns the measured-data options dialog");
            tryCompare(options, "opened", true, 5000, "ADR-0126: the reflection read reaches the real options dialog");
            optionsClosed.target = options;
            optionsClosed.clear();
            verify(optionsClosed.valid, "The options window exposes its closed signal");
            const wavelength = "instrument.setup_wavelength";
            compare(options.essentials.map(value => value.item), essentials,
                    "ADR-0126: the reflection question asks only for values missing from the fixture and target");
            if (wavelengthText !== undefined) {
                // The fixture accepts and closes the file chooser without the window manager.
                appWindow.requestActivate();
                tryCompare(appWindow, "active", true, 2000, "The options window is active after closing the fixture-driven file chooser");
                const field = findChild(options.contentItem, "dataLoad.essential." + wavelength);
                verify(field !== null, "ADR-0126: the options dialog exposes the required wavelength field");
                mouseClick(field, field.width / 2, field.height / 2);
                tryCompare(field, "activeFocus", true, 2000, "The wavelength field receives focus before typing");
                verify(SettingsProof.type(field, wavelengthText), "The plain file uses the wavelength recorded in the paired FullProf header");
            }
            const ok = options.standardButton(Dialog.Ok);
            verify(ok !== null && ok.visible, "ADR-0126: the measured-data options expose OK");
            tryCompare(ok, "enabled", true, 2000, "ADR-0126: the supplied essentials permit the load to proceed");
            mouseClick(ok, ok.width / 2, ok.height / 2);
            tryCompare(optionsClosed, "count", 1, 5000, "The measured-data options window must emit closed after OK");
            tryCompare(options, "visible", false, 2000, "The closed options window leaves the experiment exposed");
            tryCompare(loadSettlements, "count", 1, 15000, "ADR-0110: the measured-data load reaches its terminal outcome");
            const settlement = loadSettlements.signalArguments[0];
            compare(settlement[0], loadId, "ADR-0110: settlement belongs to the reflection action's own load");
            compare(settlement[1], true, "ADR-0110: the reflection load settles successfully: " + project.lastError);
            compare(Session.project, project, "The measured file is published to the original project");
        } finally {
            optionsClosed.target = null;
            loadSettlements.target = null;
            Preferences.askDataLoadOptions = askOptions;
        }
    }
    // The experiment holds measured reflections: the load waits for the answer to one question (ADR-0149).
    function replaceReflections(experiment, file) {
        verify(!Session.project.loadDataInto(experiment, singleCrystalFixture(file)), "Loading over measured reflections must ask first");
        const asked = () => Probe.objectsNamed(appWindow, "datasets.replaceData").find(question => question.opened);
        tryVerify(() => asked() !== undefined, 3000, "The question about the replaced reflections must be shown");
        MeasuredLoad.answerOneWay(test, asked(), true);
    }
    function test_create_single_crystal_then_load_reflections_data() {
        let cases = [];
        for (const extension of ["int", "dat"])
            for (const dark of [false, true])
                cases.push({
                    tag: extension + "-" + (dark ? "dark" : "light"),
                    extension: extension,
                    dark: dark,
                    page: "experiment"
                });
        return cases;
    }
    function closeTypeOptions(popup) {
        optionsClosed.target = popup;
        optionsClosed.clear();
        try {
            verify(optionsClosed.valid, "The experiment Type popup exposes its closed signal");
            popup.close();
            tryCompare(optionsClosed, "count", 1, 2000, "The experiment Type popup finishes closing before the next press");
        } finally {
            optionsClosed.target = null;
        }
    }
    function test_create_single_crystal_then_load_reflections(data) {
        // Existing TOF view gates still require that path independently; this witness selects only working modes.
        const tofOpened = Session.openProject(singleCrystalFixture("projects/sc-neut-tof_taurine_basic"));
        if (tofOpened)
            tryCompare(Session.project, "calculating", false, 10000, "The TOF capability witness must finish before choosing available beam modes");
        const tofAvailable = tofOpened && Session.project.currentExperiment.singleCrystalReflections.calculatedShown && Session.project.currentExperiment.singleCrystalReflections.count > 0;
        openSingle(data);
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        expand("group.experiments");
        const count = Session.project.experiments.count;
        const create = Ui.find(Ui.page(appWindow), "experiments.create", true);
        verify(create !== null && create.enabled, "The actual Experiment sidebar must expose Create experiment");
        Ui.scrollIntoView(create);
        Ui.click(test, Probe, appWindow, "experiments.create");
        const createDialog = Ui.experimentDialog(test, appWindow, "experiments.createDialog");
        const createButton = Ui.dialogButton(createDialog, "experiments.createDialog.create");
        verify(createButton && createButton.enabled, "The real Create dialog has an enabled acceptance button");
        mouseClick(createButton, createButton.width / 2, createButton.height / 2);
        tryCompare(createDialog, "visible", false, 2000, "Accepting Create closes the dialog");
        tryCompare(Session.project.experiments, "count", count + 1, 2000, "Accepting Create experiment adds a real empty experiment");
        let type = Ui.openExperimentType(test, Probe, appWindow, count);
        const form = Ui.experimentTypeField(test, type, "sampleForm");
        verify(form !== null && form.enabled, "A newly created experiment must allow powder or single crystal before its data are loaded");
        compare(JSON.stringify(Probe.rows(form.options).map(row => row.token).sort()), JSON.stringify(["powder", "single crystal"]), "The pre-data sample-form selector must offer both implemented sample forms");
        chooseTypeToken(type, "sampleForm", "single crystal");
        tryCompare(Session.project.currentExperiment, "sampleFormToken", "single crystal", 2000, "Choosing single crystal through the real popup must replace the created experiment's type");
        closeTypeOptions(type);
        let groups = [];
        for (const tab of ["basic", "extras"]) {
            Ui.click(test, Probe, appWindow, "sideBar.tab." + tab);
            const required = tab === "basic" ? "extinction" : "refln";
            tryVerify(() => Ui.groupNames(Ui.page(appWindow)).includes(required), 2000, "The selected sidebar tier must finish loading its required single-crystal category: " + required);
            groups = groups.concat(Ui.groupNames(Ui.page(appWindow)));
        }
        verify(groups.includes("extinction") && groups.includes("refln"), "Choosing single crystal before data must expose extinction and reflection categories");
        verify(["background", "peak", "peak_profile", "excluded_region", "excluded_regions"].every(name => !groups.includes(name)), "A created single crystal must omit all powder-only categories before data loading");
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        tryVerify(() => Ui.find(Ui.page(appWindow), "group.experiments", true) !== null, 2000, "Returning to Basic must load the experiment explorer before checking type controls");
        expand("group.experiments");
        type = Ui.openExperimentType(test, Probe, appWindow, count);
        const probe = Ui.experimentTypeField(test, type, "radiationProbe");
        const beam = Ui.experimentTypeField(test, type, "beamMode");
        verify(probe !== null && !probe.enabled && probe.token === "neutron", "Single crystal must fix the probe to neutron and disable the unavailable X-ray choice; enabled=" + (probe ? probe.enabled : "absent") + ", value=" + (probe ? probe.token : "absent") + ", model=" + Session.project.currentExperiment.radiationProbeToken);
        compare(Probe.rows(probe.options).filter(row => row.enabled).map(row => row.token), ["neutron"], "Only neutron is supported in the single-crystal probe model");
        verify(beam !== null, "The single-crystal experiment exposes its beam selector");
        const expectedModes = tofAvailable ? ["constant wavelength", "time-of-flight"] : ["constant wavelength"];
        compare(Probe.rows(beam.options).filter(row => row.enabled).map(row => row.token), expectedModes, "The single-crystal beam selector enables only independently working beam modes");
        compare(beam.enabled, expectedModes.length > 1, "The beam selector must be disabled exactly while only one single-crystal mode works");
        verifyUnavailableTypeChoice(probe);
        if (!tofAvailable)
            verifyUnavailableTypeChoice(beam);
        chooseTypeToken(type, "sampleForm", "powder");
        tryCompare(Session.project.currentExperiment, "sampleFormToken", "powder", 2000, "The created experiment must switch back to powder while still empty");
        chooseTypeToken(type, "sampleForm", "single crystal");
        tryCompare(Session.project.currentExperiment, "sampleFormToken", "single crystal", 2000, "The final pre-data choice must again be single crystal");
        closeTypeOptions(type);
        // The cell holds a Load button narrower than itself: a press beside the button selects the row.
        const loadCell = Ui.control(Probe, appWindow, "experiments.loadData." + Session.project.currentExperimentIndex);
        verify(loadCell !== null, "The created experiment's Data cell is exposed after closing Type options");
        Ui.scrollIntoView(loadCell);
        verify(waitForPolish(appWindow.contentItem), "The experiment row finishes layout before input");
        const load = Render.descendants(loadCell).find(item => item !== loadCell && item.text === "Load" && typeof item.clicked === "function");
        verify(load && load.enabled && Ui.exposed(load), "The created experiment's data cell shows an enabled Load button");
        const loadPoint = Ui.clickPoint(load);
        let pressDelay = 0;
        for (let parent = load.parent; parent; parent = parent.parent)
            if (typeof parent.pressDelay === "number")
                pressDelay = Math.max(pressDelay, parent.pressDelay + 1);
        mouseClick(load, loadPoint.x, loadPoint.y, undefined, undefined, pressDelay);
        const menu = findChild(Ui.page(appWindow), "experiments.load.dataMenu");
        verify(menu !== null, "The Experiment page owns the measured-data menu");
        tryCompare(menu, "opened", true, 3000, "The Data cell opens its measured-data menu after Type closes");
        compare(menu.target, Session.project.currentExperiment, "The menu opens for the created experiment");
        const action = Array.from({length: menu.count}, (_, index) => menu.itemAt(index))
            .find(item => item && item.objectName === "experiments.load.dataFiles");
        verify(action && action.enabled && Ui.exposed(action), "The opened measured-data menu offers the visible local-files action");
        const point = Ui.clickPoint(action);
        mouseClick(action, point.x, point.y);
        let dialog;
        tryVerify(() => {
            dialog = SettingsProof.projectFileDialogs(appWindow, false).find(item => /reflection/i.test(item.title));
            return dialog !== undefined;
        }, 2000, "The real measured-data menu action must open the reflection-file chooser");
        verify(dialog.nameFilters.some(filter => filter.includes("*.int") && filter.includes("*.dat")), "The reflection chooser must offer FullProf int and plain reflection dat files");
        const file = singleCrystalFixture("fullprof/sc-neut-cwl_tbti_basic/tbti." + data.extension);
        const plain = data.extension === "dat";
        // The paired FullProf .int header supplies this wavelength for the same observations.
        loadReflections(() => verify(SettingsProof.chooseProjectLocation(dialog, file, false),
                                     "The real reflection chooser delivers the committed measurement file"),
                        plain ? ["instrument.setup_wavelength"] : [], plain ? "0.7930" : undefined);
        const expected = JSON.parse(singleCrystalText("fullprof.json")).cases["sc-neut-cwl_tbti_basic"].input_rows;
        const reflections = Session.project.currentExperiment.singleCrystalReflections;
        tryCompare(reflections, "count", expected.length, 5000,
                   "The successfully loaded experiment must publish every measured reflection");
        const rows = Probe.rows(reflections);
        verify(rows.every((row, i) => row.h === expected[i][0] && row.k === expected[i][1] && row.l === expected[i][2] && row.intensityMeas === expected[i][3] && row.intensityMeasSu === expected[i][4]), "Both reflection file formats must preserve the independent signed indices, measured values and uncertainties");
        type = Ui.openExperimentType(test, Probe, appWindow, count);
        const fixedForm = Ui.experimentTypeField(test, type, "sampleForm");
        verify(fixedForm !== null && !fixedForm.enabled && fixedForm.token === "single crystal", "Loading reflections must fix the created experiment's sample form");
        verify(!Ui.experimentTypeField(test, type, "radiationProbe").enabled && !Ui.experimentTypeField(test, type, "beamMode").enabled, "Loaded reflection data must fix the experiment type axes");
    }
    function test_weak_negative_f_axes() {
        const location = SettingsProof.copyProject(singleCrystalFixture("projects/sc-neut-cwl_tbti_basic"));
        let source = singleCrystalText("projects/sc-neut-cwl_tbti_basic/experiments/experiment.edi");
        source = source.slice(0, source.indexOf("loop_\n_refln.index_h")) + "loop_\n_refln.index_h\n_refln.index_k\n_refln.index_l\n_refln.intensity_meas\n_refln.intensity_meas_su\n2 2 2 -4 .7\n4 0 0 0 1.3\n2 2 0 .04 .8\n4 4 0 9 .6\n";
        verify(SettingsProof.write(location, "experiments/experiment.edi", source), "The F-axis witness must write signed measured reflections");
        const chart = openComparison({
            dark: false,
            page: "experiment"
        }, location);
        selectQuantity(chart, 1);
        const model = Session.project.currentExperiment.singleCrystalReflections;
        const measured = [-4, 0, .04, 9], su = [.7, 1.3, .8, .6];
        const points = SettingsProof.points(Review.find(chart, "singleCrystal.points"));
        compare(points.length, 4, "F axes must retain weak, zero and negative measured reflections");
        for (let i = 0; i < 4; ++i) {
            const f = Math.sqrt(Math.max(0, measured[i]));
            verify(Math.abs(points[i].y - f) < 1e-12, "Negative measured F squared must plot at F zero and positive rows at their square root");
            verify(Math.abs(model.measuredFSu[i] - su[i] / (f + Math.sqrt(f * f + su[i]))) < 1e-12, "Every amplitude uncertainty must follow Xtal ADDREF, including zero and negative intensities");
        }
    }
    function test_multidataset_split_stacked_and_legend() {
        const chart = openSingle({
            dark: false,
            page: "experiment"
        }, singleCrystalFixture("projects/sc-neut-tof_taurine_basic"));
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        tryVerify(() => Ui.groupNames(Ui.page(appWindow)).includes("instrument"), 2000, "TOF single crystals must retain their informational Instrument group");
        const instrument = expand("group.instrument");
        const band = Review.find(instrument, "instrument.wavelengthBand");
        verify(band !== null && band.readOnly && !band.editable && !band.parameter.fittable, "The TOF wavelength band must be a disabled informational field");
        const experiment = Session.project.currentExperiment;
        verify(!Probe.rows(Session.project.parameters).some(row => row.category === "instrument"), "A TOF single crystal must contribute no unused instrument fit parameters");
        loadReflections(() => replaceReflections(experiment, "multidataset.int"), []);
        tryVerify(() => !Session.project.calculating, 10000, "Every imported dataset must finish calculation");
        const experiments = Probe.rows(Session.project.experiments).map(row => row.experiment);
        compare(experiments.length, 3, "FullProf dataset flags must create one experiment per distinct dataset");
        const rows = experiments.map(e => Probe.rows(e.singleCrystalReflections));
        compare(rows.map(r => r.length).join(","), "2,1,1", "Each FullProf dataset must keep exactly its own ordered observations");
        compare(rows[0].map(r => r.wavelength).join(","), "1.3,1.7", "FullProf wavelength column seven must survive the split");
        const notices = Probe.rows(Session.loadWarnings).filter(r => /su 0/.test(r.message));
        compare(notices.length, 1, "The multi-dataset load must post one summary of forbidden zero-su rows");
        for (const page of ["experiment", "analysis"]) {
            Ui.click(test, Probe, appWindow, "appBar.tab." + page);
            tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1, 3000, "The selected workflow page must enter the viewport before its Stacked action");
            tryVerify(() => {
                const candidate = Ui.find(Ui.page(appWindow), "mainArea.tab.stacked", true);
                return candidate !== null && candidate.enabled;
            }, 3000, "Several single crystals must enable Stacked on both workflow pages");
            const tab = Ui.find(Ui.page(appWindow), "mainArea.tab.stacked", true);
            mouseClick(tab, tab.width / 2, tab.height / 2);
            const stacked = Review.find(Ui.page(appWindow), "singleCrystal.stacked");
            tryVerify(() => stacked !== null && stacked.shown && Ui.exposed(stacked) && stacked.models.length === 3, 3000, "The Stacked chart must contain every imported dataset");
            verify(waitForRendering(stacked), "The Stacked chart must draw all imported experiments");
            const legend = Review.find(stacked, "singleCrystal.legend"), toggle = toolbarControl(stacked, "legend");
            verify(legend !== null && legend.visible && toggle !== null && toggle.checked, "Stacked legend must start visible with its real toolbar toggle");
            for (let i = 0; i < 3; ++i) {
                const layer = Review.find(stacked, "singleCrystal.points." + i);
                verify(layer !== null && SettingsProof.points(layer).length === rows[i].length, "Each Stacked series must draw exactly its experiment's reflections");
            }
            verify(waitForPolish(stacked), "The visible Stacked toolbar must finish layout before the legend click");
            tryVerify(() => Ui.exposed(toggle), 3000, "The Stacked legend toggle must enter the viewport after the tab transition");
            legendButton = toggle;
            legendClicks.clear();
            verify(waitForRendering(stacked), "The settled Stacked toolbar must render before pointer delivery");
            const point = Ui.clickPoint(toggle);
            verify(point !== null, "The legend button must have an unclipped pointer target");
            mouseClick(toggle, point.x, point.y, Qt.LeftButton, Qt.NoModifier, 20);
            tryCompare(legendClicks, "count", 1, 1000, "The actual Stacked legend button must receive the pointer click");
            tryCompare(legend, "visible", false, 1000, "The real legend button must hide the Stacked legend");
            legendButton = null;
        }
    }
    function test_plain_reflections_one_warning() {
        const chart = openSingle({
            dark: false,
            page: "experiment"
        });
        Session.loadWarnings.dismissAll();
        loadReflections(() => replaceReflections(Session.project.currentExperiment, "mixed.hkl"), []);
        tryVerify(() => !Session.project.calculating, 10000, "The valid plain reflections must calculate normally");
        // A row of h k l = 0 0 0 would end the list, so the row without an uncertainty is 0 0 2.
        compare(Probe.rows(Session.project.currentExperiment.singleCrystalReflections).length, 2, "Plain reflection import must retain valid signed rows and skip unparsed lines");
        const messages = Probe.rows(Session.loadWarnings).filter(r => /skipped/.test(r.message));
        compare(messages.length, 1, "A plain reflection load must post exactly one skip warning");
        verify(/4/.test(messages[0].message) && /1, 2, 4, 6/.test(messages[0].message), "The plain-file summary must name the skipped count and physical lines");
    }
    // The report makes a table or a chart once it comes within a screen of the view (the owner, 2026-12-18): until `item`
    // is there, the page is scrolled down by a screen.
    function madeNearView(preview, item) {
        if (item)
            return true;
        preview.contentY = Math.min(preview.contentY + preview.height, preview.contentHeight - preview.height);
        return false;
    }
    function fittedReport(data) {
        const location = SettingsProof.copyProject(singleCrystalFixture("projects/sc-neut-cwl_tbti_isotropic-extinction"));
        openSingle({
            dark: data.dark,
            page: "analysis"
        }, location);
        const project = Session.project;
        project.currentExperiment.scale.free = true;
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        const start = Ui.control(Probe, appWindow, "statusBar.fit.button");
        verify(start !== null && start.clickable, "The report witness must fit actual single-crystal reflections through Start fitting");
        Ui.scrollIntoView(start);
        verify(waitForPolish(appWindow.contentItem), "The report witness's fit action must settle before input");
        const point = Ui.clickPoint(start);
        verify(point !== null, "The report witness's fitting button must be in its sidebar viewport");
        mouseClick(start, point.x, point.y);
        const dialog = findChild(appWindow, "fit.results");
        tryVerify(() => dialog !== null && dialog.opened && !project.fit.running, 15000, "The report witness must complete a normal fit before inspecting agreement factors");
        dialog.close();
        Ui.click(test, Probe, appWindow, "appBar.tab.report");
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem, 0, 0).x) < 1, 3000, "The report workflow must finish entering the real viewport before preview inspection");
        const preview = Review.find(Ui.page(appWindow), "report.preview");
        verify(preview !== null, "The actual Report workflow must expose its live production preview");
        // Before: the first model with the experiment, which may be the outline without charts. After: the whole report.
        tryVerify(() => project.report.complete && preview.model.experiments && preview.model.experiments.length === 1, 5000, "The complete report must contain its fitted single-crystal experiment");
        verify(waitForPolish(preview), "The report preview delegates must finish layout after the page transition");
        return {
            location: location,
            project: project,
            preview: preview
        };
    }
    function reportChartValues(model, expected) {
        const experiment = model.experiments[0];
        const crystal = experiment.single_crystal;
        verify(crystal !== undefined && crystal !== null, "The report model must carry a populated single-crystal chart rather than an empty pattern chart");
        compare(crystal.calc.length, expected.length, "The report must carry every calculated reflection point");
        for (let i = 0; i < expected.length; ++i) {
            compare(JSON.stringify([crystal.h[i], crystal.k[i], crystal.l[i]]), JSON.stringify([expected[i].h, expected[i].k, expected[i].l]), "The report chart must preserve each reflection's signed identity");
            compare(crystal.meas[i], expected[i].intensityMeas, "The report chart must use the project's measured reflection values");
            compare(crystal.su[i], expected[i].intensityMeasSu, "The report chart's bars must use the project's own reflection uncertainties");
            compare(crystal.calc[i], expected[i].intensityCalc, "The report chart must use the project's current calculated reflection values");
        }
        verify(!experiment.pattern || experiment.pattern.series.length === 0, "A single-crystal report must not retain an empty powder-series substitute");
        return crystal;
    }
    function savedReportFiles(witness) {
        const report = witness.project.report;
        report.embedLibraries = true;
        report.writesHtml = true;
        report.writesPdf = true;
        report.setIncluded("charts", true);
        // Export is in Main since the owner's 2026-12-08 change.
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        Ui.expandGroup(test, Probe, appWindow, "group.reportExport");
        const action = Ui.find(Ui.page(appWindow), "report.save", true);
        verify(action !== null && action.enabled, "Report Main must expose its actual Save report action");
        Ui.scrollIntoView(action);
        Ui.click(test, Probe, appWindow, "report.save");
        tryVerify(() => report.savedReports.some(row => row.format === "html" && row.state === "current") && report.savedReports.some(row => row.format === "pdf" && row.state === "current"), 30000, "The actual export action must publish both HTML and PDF for the fitted single crystal");
        return {
            html: SettingsProof.childUrl(witness.location, "reports/" + report.savedReports.find(row => row.format === "html").name),
            pdf: SettingsProof.childUrl(witness.location, "reports/" + report.savedReports.find(row => row.format === "pdf").name)
        };
    }
    function reportReflectionTable(model, expected, report = null) {
        const category = model.experiments[0].categories.find(category => category.id === "refln");
        verify(category !== undefined, "The single-crystal report must include a reflections category after its chart");
        const table = category.table;
        compare(JSON.stringify(table.columns.slice(0, 3)), JSON.stringify(["h", "k", "l"]), "The report reflection table must keep the three signed indices in separate columns");
        verify(table.columns.length === 7 && /F².*meas/.test(table.columns[3]) && /s.u./.test(table.columns[4]) && /F².*calc/.test(table.columns[5]) && /meas.*calc.*s.u./.test(table.columns[6]), "The report reflection columns must contain measured F-squared, uncertainty, calculated F-squared and normalised residual");
        let rows = table.rows;
        if (report !== null) {
            verify(typeof table.rows_key === "string" && table.rows_key.length > 0, "ADR-0102: the live preview must keep the long reflection table in its windowed model");
            compare(table.row_count, expected.length, "The live preview must advertise the complete stored reflection count");
            rows = Probe.rows(report.rowsModel(table.rows_key)).map(row => row.cells.split("\u001f"));
        }
        compare(rows.length, expected.length, "The report reflection table must have exactly one row for every project reflection");
        for (let i = 0; i < expected.length; ++i) {
            const row = rows[i], reflection = expected[i];
            compare(JSON.stringify(row.slice(0, 3).map(Number)), JSON.stringify([reflection.h, reflection.k, reflection.l]), "The report table must retain the signed reflection identity and input order");
            const numbers = [reflection.intensityMeas, reflection.intensityMeasSu, reflection.intensityCalc];
            for (let j = 0; j < numbers.length; ++j) {
                const number = numbers[j];
                const magnitude = Math.abs(number);
                const shown = row[j + 3];
                if (magnitude !== 0 && (magnitude < 0.001 || magnitude >= 1000))
                    compare(shown, Ui.threeDigitDisplay(number), "Reflection values keep up to three significant digits in the required notation at row " + i + ", column " + (j + 3));
                else
                    verify(!/\.\d*0$|\.$/.test(shown) && !/\.\d{4}/.test(shown) && Math.abs(Number(shown.replace("−", "-")) - number) <= .00050001,
                           "Reflection values have up to three decimals and no zeros at the end at row " + i + ", column " + (j + 3) + ": " + shown);
            }
            compare(row[6], ((reflection.intensityMeas - reflection.intensityCalc) / reflection.intensityMeasSu).toFixed(2), "The report's normalised residual must use an independent measured-minus-calculated-over-uncertainty formula");
        }
        return { columns: table.columns, rows: rows };
    }
    function test_single_crystal_report_reflection_list_data() {
        return test_single_crystal_report_chart_and_outputs_data();
    }
    function test_single_crystal_report_reflection_list(data) {
        const witness = fittedReport(data);
        const expected = Probe.rows(witness.project.currentExperiment.singleCrystalReflections);
        verify(expected.length > 100, "The reflection-list witness must exercise a long table rather than a one-page list");
        const table = reportReflectionTable(witness.preview.model, expected, witness.project.report);
        tryVerify(() => {
            const chart = Review.find(witness.preview, "report.singleCrystal");
            return madeNearView(witness.preview, chart);
        }, 10000, "Scrolling through the report must finish loading its single-crystal chart");
        let actual;
        tryVerify(() => {
            actual = Render.descendants(witness.preview).find(item => item.columns && item.columns.length === 7 && item.columns[0] === "h" && item.rowCount === expected.length);
            return madeNearView(witness.preview, actual);
        }, 10000, "The live Report page must render the reflection model with its production report table");
        Ui.scrollIntoView(actual);
        verify(waitForPolish(actual) && waitForRendering(actual), "The reflection report table must settle in the live viewport");
        const list = Render.descendants(actual).find(item => typeof item.positionViewAtIndex === "function" && item.count === expected.length);
        verify(list !== undefined, "A long report reflection table must expose its real scrolling row view");
        for (const index of [0, Math.floor(expected.length / 2), expected.length - 1]) {
            list.positionViewAtIndex(index, ListView.Contain);
            const expectedLabels = table.rows[index].join("").replace(/\s/g, "");
            tryVerify(() => {
                const item = list.itemAtIndex(index);
                if (item === null)
                    return false;
                Ui.scrollIntoView(item);
                const labels = Render.texts(item).map(label => label.text).join("").replace(/\s/g, "");
                return Ui.rendered(item) && labels === expectedLabels;
            }, 3000, "The first, middle and last report rows must render all seven complete reflection values, including row " + index);
        }
        tryVerify(() => {
            const chart = Review.find(witness.preview, "report.singleCrystal");
            return chart !== null && chart.height > 0 && actual.height > 0 &&
                actual.mapToItem(witness.preview, 0, 0).y > chart.mapToItem(witness.preview, 0, chart.height).y;
        }, 10000, "The finished report reflection table is laid out after its single-crystal chart");
        const files = savedReportFiles(witness);
        const savedTable = reportReflectionTable(SettingsProof.htmlModel(files.html), expected);
        const html = SettingsProof.htmlEvolutionFacts(files.html);
        verify(!html.error && html.wide.ready && html.narrow.ready, "The reflection-list HTML must render in the actual browser at both viewports; observer=" + (html.error || "ready"));
        for (const view of [html.wide, html.narrow]) {
            const rendered = view.tables.find(candidate => candidate.columns.length === 7 && candidate.columns[0] === "h" && candidate.columns[1] === "k");
            verify(rendered !== undefined, "The actual saved HTML DOM must contain the seven-column reflection table");
            compare(JSON.stringify(rendered.columns), JSON.stringify(savedTable.columns), "The saved HTML must render every reflection column header");
            compare(JSON.stringify(rendered.rows), JSON.stringify(savedTable.rows), "The actual saved HTML must render every reflection row without truncation or omission");
        }
        const pdf = SettingsProof.pdfFacts(files.pdf);
        verify(!pdf.error && pdf.pages.length > 1, "The reflection report must export a parseable multi-page PDF");
        const compact = text => text.replace(/\s/g, "").replace(/−/g, "-");
        const header = compact(table.columns.join(""));
        const rowTexts = table.rows.map(row => compact(row.join("")));
        const seen = Array(expected.length).fill(0);
        let reflectionPages = 0;
        for (const page of pdf.pages) {
            const lines = page.lines.map(line => ({
                        text: compact(line.text),
                        y: line.y
                    }));
            const rows = lines.filter(line => rowTexts.includes(line.text));
            if (rows.length === 0)
                continue;
            ++reflectionPages;
            const heading = lines.find(line => line.text === header);
            verify(heading !== undefined && rows.every(row => row.y > heading.y), "Every PDF page carrying reflection rows must repeat the complete header above them");
            for (const row of rows)
                ++seen[rowTexts.indexOf(row.text)];
        }
        verify(reflectionPages >= 2, "The long single-crystal reflection list must continue across multiple PDF pages");
        verify(seen.every(count => count === 1), "The exported PDF must render every complete reflection row exactly once across its pages");
    }
    function test_single_crystal_report_chart_and_outputs_data() {
        return [
            {
                tag: "light",
                dark: false
            },
            {
                tag: "dark",
                dark: true
            }
        ];
    }
    function test_single_crystal_report_chart_and_outputs(data) {
        const witness = fittedReport(data);
        const expected = Probe.rows(witness.project.currentExperiment.singleCrystalReflections);
        const model = witness.preview.model;
        const crystal = reportChartValues(model, expected);
        const categories = model.experiments[0].categories;
        const rows = categories.reduce((all, category) => all.concat(category.rows || []), []);
        verify(rows.some(row => /wavelength|λ/i.test(row.label)), "The single-crystal report must list its wavelength");
        const extinction = categories.find(category => category.id === "extinction");
        verify(extinction !== undefined && extinction.rows.some(row => /type|model/i.test(row.label) && /becker/i.test(row.text)) && extinction.rows.some(row => /distribution|model/i.test(row.label) && /gauss|lorentz/i.test(row.text)), "The single-crystal report must list its extinction model and mosaic distribution");
        verify(rows.some(row => /radius/i.test(row.label)) && rows.some(row => /mosaic spread/i.test(row.label)), "The single-crystal report must list the descriptive extinction values");
        verify(rows.some(row => /reflection/i.test(row.label) && Number(row.text) === expected.length), "The single-crystal report must state the actual reflection count");
        const fitRows = model.analysis_categories.reduce((all, category) => all.concat(category.rows || []), []);
        const rRow = fitRows.find(row => row.label === "R(F²)");
        const wrRow = fitRows.find(row => row.label === "WR(F²)");
        verify(rRow !== undefined && wrRow !== undefined && !fitRows.some(row => /Rwp|profile R/i.test(row.label)), "The report must label single-crystal R-F-squared and weighted-R-F-squared agreement factors");
        const r = 100 * expected.reduce((sum, row) => sum + Math.abs(row.intensityMeas - row.intensityCalc), 0) / expected.reduce((sum, row) => sum + Math.abs(row.intensityMeas), 0);
        const wr = 100 * Math.sqrt(expected.reduce((sum, row) => sum + Math.pow((row.intensityMeas - row.intensityCalc) / row.intensityMeasSu, 2), 0) / expected.reduce((sum, row) => sum + Math.pow(row.intensityMeas / row.intensityMeasSu, 2), 0));
        verify(matchesDisplayed(rRow.text, r) && matchesDisplayed(wrRow.text, wr), "The report's agreement percentages must match independent residual formulas");
        let chart = null;
        tryVerify(() => {
            chart = Review.find(witness.preview, "report.singleCrystal");
            return madeNearView(witness.preview, chart);
        }, 10000, "The live Report page must draw its single-crystal chart");
        Ui.scrollIntoView(chart);
        verify(waitForPolish(chart) && waitForRendering(chart), "The report's single-crystal chart must reach a visible rendered frame");
        const layer = Review.find(chart, "singleCrystal.points");
        const points = SettingsProof.points(layer);
        verify(points.length === expected.length && points.every((point, i) => point.x === crystal.calc[i] && point.y === crystal.meas[i]), "The actual report preview must plot every calculated/measured reflection pair");
        const graph = ChartOracle.graph(chart);
        verify(graph !== null && Array.from(graph.seriesList).some(series => {
            const values = ChartOracle.points(series);
            return values.length >= 2 && values[0].x !== values[values.length - 1].x && values.every(point => point.x === point.y);
        }), "The actual report chart must draw a nonzero-length equality diagonal");
        checkErrorBar(chart, layer, JSON.parse(singleCrystalText("fullprof.json")).cases["sc-neut-cwl_tbti_isotropic-extinction"].input_rows, false, witness.preview);
        const files = savedReportFiles(witness);
        reportChartValues(SettingsProof.htmlModel(files.html), expected);
        const html = SettingsProof.htmlEvolutionFacts(files.html);
        verify(!html.error && html.wide.ready && html.narrow.ready, "The saved single-crystal HTML must render in the actual browser at both viewports; observer=" + (html.error || "ready"));
        for (const view of [html.wide, html.narrow]) {
            verify(view.patterns.length === 1 && view.patterns[0].svgCount > 0, "The saved HTML must draw one populated single-crystal SVG or canvas chart");
            const plot = view.patterns[0];
            const trace = plot.traces.find(trace => trace.mode === "markers" && trace.x.length === expected.length);
            verify(trace !== undefined && trace.x.every((value, i) => value === expected[i].intensityCalc) && trace.y.every((value, i) => value === expected[i].intensityMeas), "Actual HTML plot traces must contain the project's own reflection coordinates");
            verify(trace.error_y && trace.error_y.visible && trace.error_y.array.every((value, i) => value === expected[i].intensityMeasSu), "The saved HTML's rendered plot must carry every measured uncertainty bar");
            verify(plot.traces.some(trace => trace.mode === "lines" && trace.x.length >= 2 && trace.x[0] !== trace.x[trace.x.length - 1] && trace.x.every((value, i) => value === trace.y[i])), "The actual HTML chart must draw the equality diagonal");
            verify(/F².*calc/.test(plot.xTitle) && /F².*meas/.test(plot.yTitle), "The saved HTML chart must label its calculated and measured F-squared axes");
        }
        const pdf = SettingsProof.pdfFacts(files.pdf);
        verify(!pdf.error && pdf.pages.length > 0, "The actual exported PDF must be parseable and contain pages");
        verify(/\bR\(F²\)/.test(pdf.text) && /\bWR\(F²\)/.test(pdf.text) && /wavelength|λ/i.test(pdf.text) && /mosaic spread|radius/i.test(pdf.text), "The exported PDF must carry the single-crystal fields and agreement factors");
        const colour = model.pattern_styles.find(style => style.key === "meas.0").light;
        const ink = SettingsProof.pdfImageColours(files.pdf, [colour]);
        verify(!ink.error && ink.images >= model.structures.length + 1 && ink.counts[colour] > expected.length, "The PDF must contain a populated reflection figure in addition to its structure figures");
        verify(ink.maxVerticalRun && ink.maxVerticalRun[colour] > Math.ceil(layer.markerSize * 2) + 2, "The PDF reflection image must draw uncertainty bars longer than its doubled-size point markers");
    }
    function openAdmission(declarations) {
        const location = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/fitting_correctness/single_crystal"));
        if (declarations) {
            const path = "experiments/bank.edi";
            verify(SettingsProof.write(location, path, SettingsProof.text(location, path) + "\n" + declarations), "The admission UI witness declares the same file categories as the native model");
        }
        verify(Session.openProject(location), "The admission project opens through the real loader: " + Session.lastError);
        tryVerify(() => !Session.project.calculating && Session.project.currentExperiment.singleCrystalReflections.calculatedShown,10000,"The admission witness publishes calculated reflection rows before inspection");
        Ui.click(test, Probe, appWindow,"appBar.tab.experiment");
        tryVerify(()=>Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem,0,0).x)<1,3000,"The admission Experiment page reaches the actual viewport");
        verify(waitForPolish(appWindow.contentItem),"The small admission fixture completes its page layout");
        let chart=null;
        tryVerify(()=>{
            const candidates=Review.descendants(appWindow.contentItem).filter(item=>item.objectName==="singleCrystal.chart" && Ui.rendered(item));
            if(candidates.length===1) chart=candidates[0];
            return candidates.length===1;
        },3000,"The admission view exposes exactly one rendered chart in the shared MainView");
        verify(waitForRendering(chart),"The admission chart reaches an actual rendered frame");
        return chart;
    }
    function test_reflection_toggle_chart_reason_and_single_undo() {
        openAdmission("");
        // Measured against calculated has a tab of its own; the Pattern tab draws the reflections on Q.
        const chart = selectComparison();
        const project = Session.project;
        const before = project.currentExperiment.text.inputText;
        Ui.click(test, Probe, appWindow, "sideBar.tab.extras");
        expand("group.refln");
        const table = Review.find(Ui.page(appWindow), "singleCrystal.reflections");
        verify(table !== null && table.count === 4, "The actual reflection table retains all independently authored measurements");
        table.positionViewAtIndex(0, ListView.Contain);
        tryVerify(() => table.itemAtIndex(0) !== null, 2000, "The selected reflection row is materialized before its toggle is clicked");
        // The table is wider than the sidebar, and the toggle is in its last column.
        table.contentX = table.originX + Math.max(0, table.contentWidth - table.width);
        const toggle = Review.find(table.itemAtIndex(0), "singleCrystal.reflections.fitUse.0");
        verify(toggle !== null, "The existing fit-use cell owns the reflection exclusion toggle");
        Ui.scrollIntoView(toggle);
        const point = Ui.pointerAfterFrame(test, appWindow, toggle);
        // A list passes a press on after a moment, which a click without any length is over by then.
        let clicks = 0;
        const clicked = () => ++clicks;
        toggle.clicked.connect(clicked);
        try {
            mousePress(toggle, point.x, point.y);
            wait(60);
            mouseRelease(toggle, point.x, point.y);
            tryVerify(() => clicks === 1, 2000, "The drawn reflection cell receives exactly one click");
        } finally {
            toggle.clicked.disconnect(clicked);
        }
        tryVerify(() => !project.calculating && /_excluded_reflection.index_h/.test(project.currentExperiment.text.inputText),
                  10000, "A physical reflection toggle publishes its calculation and writes the exclusion loop in the same project");
        const dimmed = Review.find(chart, "singleCrystal.leftOut"), included = Review.find(chart, "singleCrystal.points");
        tryVerify(() => SettingsProof.points(dimmed).length === 1 && SettingsProof.points(included).length === 3, 3000, "Exactly the user-omitted reflection moves to the chart's dimmed layer");
        verify(dimmed.opacity > 0 && dimmed.opacity < included.opacity, "A user exclusion remains visible at a dimmed opacity");
        const pointer = Review.find(chart, "singleCrystal.pointer");
        verify(pointer !== null && Ui.exposed(pointer), "The excluded reflection's reason is checked through the actual chart pointer");
        const excluded = SettingsProof.points(dimmed)[0];
        mouseMove(pointer, (excluded.x-dimmed.xMin)/(dimmed.xMax-dimmed.xMin)*pointer.width,
                  (1-(excluded.y-dimmed.yMin)/(dimmed.yMax-dimmed.yMin))*pointer.height);
        const said = () => {
            const tooltip = Review.find(chart, "singleCrystal.hover");
            return tooltip === null ? "" : Ui.text(tooltip);
        };
        tryVerify(() => /1 0 0/.test(said()) && /user|omitt|exclud/i.test(said()), 2000, "Hovering a dimmed point explains its user exclusion rather than a fit cutoff");
        project.undo();
        tryVerify(() => !project.calculating, 10000, "Undo of the actual reflection toggle settles");
        compare(project.currentExperiment.text.inputText, before, "One undo restores the pre-toggle exclusion declaration exactly");
        tryVerify(() => SettingsProof.points(dimmed).length === 0 && SettingsProof.points(included).length === 4, 3000, "Undo restores every chart point to its former included layer");
    }
    function test_single_crystal_range_group_edits_and_undo() {
        openAdmission("loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n_excluded_region.axis\n1 3 6 d_spacing\n");
        const project = Session.project;
        const before = project.currentExperiment.text.inputText;
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        const rangeGroups = Ui.groupNames(Ui.page(appWindow)).filter(name => /excluded.*region/.test(name));
        compare(rangeGroups, ["excluded_region"], "Single-crystal exclusions share one range group with the powder prior implementation");
        const start = Review.find(expand("group.excluded_region"), "excludedRegion.start.0");
        verify(start !== null && !start.readOnly, "The shared range group exposes the real editable start endpoint");
        Ui.scrollIntoView(start);
        verify(waitForPolish(appWindow.contentItem), "The range endpoint finishes layout before keyboard editing");
        const target = Ui.clickPoint(start);
        verify(target !== null, "The single-crystal range endpoint is reachable by real input");
        mouseClick(start, target.x, target.y);
        start.forceActiveFocus();
        verify(SettingsProof.type(start, "2.5") && SettingsProof.key(start, Qt.Key_Return), "The range editor receives actual keyboard text and Return");
        tryVerify(() => !project.calculating, 10000, "The range endpoint edit publishes its later calculation");
        verify(project.currentExperiment.text.inputText !== before && /2.5/.test(project.currentExperiment.text.inputText), "The endpoint editor changes the saved range state used by the fit");
        project.undo();
        tryVerify(() => !project.calculating, 10000, "Undo of the range edit settles");
        compare(project.currentExperiment.text.inputText, before, "One undo restores the complete single-crystal range and its axis");
    }

    function chooseAdmissionToken(box, token) {
        verify(box.enabled, "An admission selector is enabled for the current measured single crystal");
        const index=box.options.indexOf(token);
        verify(index>=0,"The dictionary-backed selector offers the declared admission choice");
        Ui.scrollIntoView(box);
        verify(waitForPolish(appWindow.contentItem),"The admission selector finishes layout before pointer input");
        const target=Ui.clickPoint(box);
        verify(target!==null,"The admission selector has a visible pointer target");
        mouseClick(box,target.x,target.y);
        tryCompare(box.popup,"opened",true,2000,"A real click opens the admission choices");
        const list=box.popup.contentItem;
        list.positionViewAtIndex(index,ListView.Contain);
        tryVerify(()=>list.itemAtIndex(index)!==null,2000,"The requested admission choice is materialized in its real popup");
        const choice=list.itemAtIndex(index);
        mouseClick(choice,choice.width/2,choice.height/2);
        tryCompare(box.popup,"visible",false,2000,"Choosing an admission token closes its real popup");
    }
    function openedChoice(box, token) {
        Ui.scrollIntoView(box);
        verify(waitForPolish(appWindow.contentItem), "The selector finishes layout before pointer input");
        const target = Ui.clickPoint(box);
        verify(target !== null, "The selector has a visible pointer target");
        mouseClick(box, target.x, target.y);
        tryCompare(box.popup, "opened", true, 2000, "A real click opens the choices");
        const list = box.popup.contentItem, index = box.options.indexOf(token);
        list.positionViewAtIndex(index, ListView.Contain);
        tryVerify(() => list.itemAtIndex(index) !== null, 2000, "The list shows the choice " + token);
        return list.itemAtIndex(index);
    }
    // The owner, 25 December 2026: merging and anisotropic Larson extinction cannot be chosen together.
    function checkRuledOut(box, token, reason) {
        const choice = openedChoice(box, token), before = box.token;
        verify(!choice.enabled, "The ruled-out choice cannot be picked: " + token);
        verify(choice.text.includes(String(Style.Colors.themeForegroundDisabled)), "The ruled-out choice is grey: " + token);
        mouseMove(appWindow.contentItem, 1, 1);
        mouseMove(choice, choice.width / 2, choice.height / 2);
        tryVerify(() => Probe.objectsWithProperty(choice, "enterAnimationDuration").some(tip => tip.visible && tip.text === reason), 5000, "The pointer over the grey choice shows why it cannot be chosen: " + token);
        mouseClick(choice, choice.width / 2, choice.height / 2);
        compare(box.token, before, "A click on the grey choice changes nothing");
        box.popup.close();
        tryCompare(box.popup, "visible", false, 2000, "The list closes");
    }
    function test_merge_and_anisotropic_extinction_rule_each_other_out() {
        openAdmission("_reflns.merge laue_class\n");
        const shown = (tab, group, name) => {
            Ui.click(test, Probe, appWindow, `sideBar.tab.${tab}`);
            tryVerify(() => Review.findGroup(Ui.page(appWindow), `group.${group}`) !== null, 2000, `The ${tab} tab loads its ${group} group`);
            return Review.find(expand(`group.${group}`), name);
        };
        const extinction = () => shown("basic", "extinction", "extinction.type");
        const merge = () => shown("extras", "refln", "reflns.merge");
        const grey = box => Probe.rows(box.options).filter(row => !box.options.isEnabled(row.token)).map(row => row.token).sort().join(" ");
        compare(grey(merge()), "", "Every merge can be chosen while the extinction allows it");
        compare(grey(extinction()), "larson-anisotropic", "With merged reflections only the anisotropic type is ruled out");
        checkRuledOut(extinction(), "larson-anisotropic", "Needs the reflections as measured: set Merge to None");
        chooseAdmissionToken(merge(), "none");
        compare(grey(extinction()), "", "Reflections as measured allow every extinction type");
        chooseAdmissionToken(extinction(), "larson-anisotropic");
        compare(grey(merge()), "laue_class point_group", "The anisotropic type leaves None as the only merge");
        checkRuledOut(merge(), "laue_class", "Anisotropic Larson extinction needs the reflections as measured: choose another extinction type");
        chooseAdmissionToken(extinction(), "larson-isotropic");
        compare(grey(merge()), "", "Another extinction type allows every merge again");
    }
    function test_merge_and_absence_selectors_edit_and_undo() {
        openAdmission("_reflns.merge laue_class\n_reflns.absences exclude\n");
        const project = Session.project;
        Ui.click(test, Probe, appWindow, "sideBar.tab.extras");
        tryVerify(() => Review.findGroup(Ui.page(appWindow), "group.refln") !== null, 2000, "The Extras tab loads its reflection group");
        const selectors = Review.descendants(expand("group.refln"));
        const merge = selectors.find(item => item.uid === "reflns.merge");
        const absences = selectors.find(item => item.uid === "reflns.absences");
        verify(merge !== undefined && absences !== undefined, "The single-crystal Extras tab exposes the dictionary-backed merge and absence selectors");
        verify(merge.visible && absences.visible, "Merge and absence choices are visible for the current experiment");
        verify(/laue_class/.test(project.currentExperiment.text.inputText), "The Extras tab reads the actual per-experiment merge declaration");
        const before=project.currentExperiment.text.inputText;
        chooseAdmissionToken(merge,"point_group");
        tryVerify(()=>/_reflns.merge\s+point_group/.test(project.currentExperiment.text.inputText),2000,"A real merge choice writes the per-experiment file declaration");
        project.undo();
        tryVerify(()=>project.currentExperiment.text.inputText===before,10000,"One undo restores the former merge policy, and the recalculation its counts");
        chooseAdmissionToken(absences,"include");
        tryVerify(()=>/_reflns.absences\s+include/.test(project.currentExperiment.text.inputText),2000,"A real absence choice writes the current experiment's file declaration");
        project.undo();
        tryVerify(()=>project.currentExperiment.text.inputText===before,10000,"One undo restores the former absence policy, and the recalculation its counts");

    }
    function openSummary(defined) {
        Session.closeProject();
        const folder=defined ? "admission_project" : "single_crystal";
        const source=SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/fitting_correctness/"+folder));
        verify(Session.openProject(source),"The reporting witness opens the independently authored reflection list: "+Session.lastError);
        tryVerify(()=>!Session.project.calculating,10000,"The reporting witness settles before its displayed statistics are read");
        if(defined) return;
        // Legacy P1, no merging: raw signed measurements, no omitted or absent rows.
        return {measured:4,unique:4,used:4,excluded:0,absent:0,mode:"none",rint:null,rsigma:7/1022};
    }
    function summaryExpected(defined) {
        if(!defined) return {measured:4,unique:4,used:4,excluded:0,absent:0,mode:"none",rint:null,rsigma:7/1022};
        // Generated by the visible reference generator; no engine output is an expectation.
        return JSON.parse(SettingsProof.text(SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/fitting_correctness/admission_project")),"reference.json")).bank;
    }
    function summaryCases() { return [{tag:"defined",defined:true},{tag:"undefined",defined:false}]; }
    function test_report_admission_summary_data() { return summaryCases(); }
    function test_report_admission_summary(data) {
        openSummary(data.defined);
        const expected=summaryExpected(data.defined);
        Ui.click(test, Probe, appWindow, "appBar.tab.report");
        tryVerify(() => Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem,0,0).x)<1, 3000, "The reporting check reaches the actual Report page");
        let preview=null;
        tryVerify(()=>{
            const candidates=Review.descendants(appWindow.contentItem).filter(item=>item.objectName==="report.preview" && Ui.rendered(item));
            if(candidates.length===1) preview=candidates[0];
            return candidates.length===1;
        },3000,"The reflection summary reaches the rendered Report preview");
        // The preview creates the figure and its label only when the view gets near it.
        let line;
        tryVerify(()=>{
            line=Review.descendants(preview).find(item=>item.objectName==="singleCrystal.reliability");
            if (!madeNearView(preview, line))
                return false;
            Ui.scrollIntoView(line);
            return Ui.exposed(line);
        },10000,"The Report states the reflections its fit used and scrolls that line into view");
        compare(Admission.problem(line.text,expected),"","The rendered Report shows each independent count, merge mode, Rint and R-sigma at its own field");
    }
    function test_single_crystal_fit_popup_has_merge_factors_data() { return summaryCases(); }
    function test_single_crystal_fit_popup_has_merge_factors(data) {
        openSummary(data.defined);
        const expected=summaryExpected(data.defined), project=Session.project;
        project.currentExperiment.scale.free=true;
        project.fit.start();
        const dialog=findChild(appWindow,"fit.results");
        tryVerify(()=>dialog!==null && dialog.opened && !project.fit.running,15000,"The reflection summary popup follows an actual completed fit");
        // One row of the table under its headings (the owner, 2026-10-21): each heading with its value.
        const cells=Ui.text(dialog.contentItem).split("\n").map(cell=>cell.trim()).filter(cell=>/[^\uE000-\uF8FF]/.test(cell));  // without the icons
        const first=cells.indexOf("Dataset"), columns=cells.indexOf("Absent")-first+1;
        verify(first>=0 && columns>1,"The fit popup heads its dataset table with the reflection counts");
        const shown=cells.slice(first,first+columns).map((heading,index)=>heading+": "+cells[first+columns+index]).join("\n");
        compare(Admission.problem(shown,expected),"","The actual fit popup shows each independent count, mode and factor, including its own undefined Rint field");
        dialog.close();
    }
    function test_single_crystal_data_summary_has_admission_counts_data() { return summaryCases(); }
    function test_single_crystal_data_summary_has_admission_counts(data) {
        openSummary(data.defined);
        const expected=summaryExpected(data.defined);
        Ui.click(test,Probe,appWindow,"appBar.tab.experiment");
        Ui.click(test,Probe,appWindow,"sideBar.tab.basic");
        tryVerify(()=>Math.abs(Ui.page(appWindow).mapToItem(appWindow.contentItem,0,0).x)<1,3000,"The reflection statistics are read on the actual Experiment page");
        Ui.click(test,Probe,appWindow,"sideBar.tab.extras");
        const summary=Review.find(expand("group.refln"),"reflns.admissionSummary");
        verify(summary!==null,"The Reflections group states the reflections the fit uses");
        // The merge mode stands in its own selector beside the counts.
        const merge=Review.descendants(Ui.page(appWindow)).find(item=>item.uid==="reflns.merge" && item.visible);
        verify(merge!==undefined,"The Reflections group shows the merge mode");
        const mode=Review.descendants(merge).find(item=>typeof item.displayText==="string").displayText;
        tryVerify(()=>{
            Ui.scrollIntoView(summary);
            return Ui.exposed(summary);
        },3000,"The reflection counts scroll into the sidebar");
        compare(Admission.problem(summary.text+"\nMerge: "+mode,expected),"","The Experiment summary displays each count, merge mode and agreement factor at its corresponding field");
    }
    function test_display_summary_gate_rejects_wrong_missing_and_unassociated_values() {
        const expected=summaryExpected(true);
        compare(Admission.problem(Admission.render(expected),expected),"","The displayed-field checker accepts independently generated values");
        for(const key of ["measured","unique","used","excluded","absent","mode","rint","rsigma"]) {
            const wrong=JSON.parse(JSON.stringify(expected));
            wrong[key]=key==="mode"?"none":(key==="rint"?null:0);
            verify(Admission.problem(Admission.render(wrong),expected)!=="","A wrong displayed count, mode, factor or fabricated undefined value cannot pass its corresponding field");
            const missing=Admission.render(expected).split("\n").filter(line=>!line.startsWith(key==="mode"?"Merge":key)).join("\n");
            verify(Admission.problem(missing,expected)!=="","A missing displayed value cannot borrow another label or number");
        }
        const undefinedExpected=summaryExpected(false), wrong=JSON.parse(JSON.stringify(undefinedExpected));
        wrong.rint=0;
        verify(Admission.problem(Admission.render(wrong)+"\nOther result: —",undefinedExpected)!=="","A dash elsewhere in a dialog cannot satisfy undefined Rint");
    }

    function test_new_single_crystal_writes_explicit_merge_defaults() {
        openAdmission("");
        Ui.click(test, Probe, appWindow, "sideBar.tab.basic");
        expand("group.experiments");
        Ui.click(test, Probe, appWindow, "experiments.create");
        const dialog = Ui.experimentDialog(test, appWindow, "experiments.createDialog");
        chooseTypeToken(dialog, "sampleForm", "single crystal");
        const create = Ui.dialogButton(dialog, "experiments.createDialog.create");
        verify(create && create.enabled, "The selected single-crystal type can be created");
        mouseClick(create, create.width / 2, create.height / 2);
        tryCompare(Session.project.currentExperiment,"sampleFormToken","single crystal",2000,"The actual Create experiment workflow produces a single crystal");
        const text=Session.project.currentExperiment.text.inputText;
        verify(/_reflns.merge\s+laue_class/.test(text),"A newly created neutron single crystal writes its explicit Laue default");
        verify(/_reflns.absences\s+exclude/.test(text),"A newly created neutron single crystal writes its explicit absence-exclusion default");
    }

}
