import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import ReportAcceptance 1.0
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiChartReference 1.0
import EdiFitReference 1.0
import PatternPolishAcceptance 1.0
import EasyApplication.Gui.Style as Style
import EasyApplication.Gui.Elements as Elements
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import "E04Review.js" as Review

// : expectations are frozen CLI fits, model data, and complete stream invariants.
TestCase {
    id: test
    name: "E05T1Fitting"
    when: windowShown
    property int savedTheme
    property var appWindow
    Component {
        id: application
        Main {}
    }
    Component {
        id: rangeField
        ParameterField {
            width: 220
            label: ""
        }
    }
    Component {
        id: ordinaryTooltip
        Elements.ToolTip {
            text: "independent style reference"
        }
    }
    function rangeTooltip(input) {
        // The pointer over the value or the keyboard focus on it shows the tooltip.
        mouseMove(input, input.width / 2, input.height / 2);
        input.forceActiveFocus();
        let warning = null;
        tryVerify(() => {
            // A table cell makes its tooltip only when it can show, in a loader of its own.
            const own = Array.from(input.children).map(child => child.item).filter(item => item);
            const says = popup => popup.opened && [input].concat(Array.from(input.children)).includes(popup.parent) && typeof popup.text === "string" && popup.text.toLowerCase().includes("outside");
            // The search of the whole window is slow, so only where the input has no tooltip of its own.
            warning = own.find(says) || Probe.visiblePopups(appWindow).find(says);
            return warning !== undefined;
        }, 15000, "Out-of-range values explain their actual range in a visible tooltip");
        const reference = createTemporaryObject(ordinaryTooltip, input);
        verify(reference !== null, "The normal app tooltip supplies the independently retained style reference");
        compare(warning.font.family, reference.font.family, "Range tooltips retain the ordinary app tooltip font");
        compare(warning.font.pixelSize, reference.font.pixelSize, "Range tooltips retain the ordinary app tooltip text size");
        compare(warning.leftPadding, reference.leftPadding, "Range tooltips retain the ordinary app tooltip padding");
        compare(warning.topPadding, reference.topPadding, "Range tooltips retain the ordinary app tooltip arrow spacing");
        const backgrounds = Render.descendants(warning.background).filter(item => item.visible && item.radius > 0 && item.color);
        verify(backgrounds.length > 0, "The actual range tooltip has the rounded app background");
        for (const background of backgrounds) {
            compare(background.radius, reference.borderRadius, "Range tooltips retain the ordinary rounded background geometry");
            verify(background.color.r >= reference.backgroundColor.r && background.color.g < reference.backgroundColor.g && background.color.b < reference.backgroundColor.b, "The actual tooltip background is tinted by the red warned text");
        }
        const shadows = Probe.objectsWithProperty(warning.background, "shadowColor").concat(Render.descendants(warning.background.parent).filter(item => item.shadowColor !== undefined));
        verify(shadows.length > 0, "The warning tooltip has its actual app border-shadow effect");
        verify(shadows.some(shadow => String(shadow.shadowColor) === String(input.color)), "The actual tooltip border-shadow uses the warned text colour");
        input.focus = false;
        warning.close();
        tryCompare(warning, "visible", false, 2000, "The actual range tooltip closes before inspecting another consumer");
    }
    property var animation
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
    property var savedMeasuredStyle
    function init() {
        savedMeasuredStyle = typeof Preferences.patternMeasuredStyle === "string" ? Preferences.patternMeasuredStyle : null;
        if (savedMeasuredStyle !== null)
            Preferences.patternMeasuredStyle = "linePoints";
        savedTheme = Style.Colors.theme;
        Style.Colors.theme = Style.Colors.Themes.LightTheme;
        Session.closeProject();
        appWindow = application.createObject(null);
        verify(appWindow !== null, " gate 1 uses the production app window");
        animation = flightControl.createObject(appWindow.contentItem);
    }
    function cleanup() {
        if (savedMeasuredStyle !== null)
            Preferences.patternMeasuredStyle = savedMeasuredStyle;
        FitOracle.disarm();
        animation.destroy();
        Session.closeProject();
        appWindow.destroy();
        Style.Colors.theme = savedTheme;
    }
    // A copy, as a fit writes its results into the project: the next run finds the example as it was.
    function open(path) {
        openUrl(FitOracle.copied(ExampleRoots.fixedArchivePath(path)));
    }
    function openUrl(location) {
        Session.openProject(location);
        verify(Session.hasProject, " gate 1 independently declared CLI input opens");
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        tryVerify(() => Ui.control(Probe, appWindow, "statusBar.fit.button") !== null, 5000, " gate 1 real fitting button reaches the selected Analysis page");
        tryVerify(() => !Session.project.calculating, 10000, " gate 1 initial calculation completes before fitting begins");
    }
    // In a narrow window the sidebar covers the chart, which then has no height.
    function wideWindow(controller) {
        appWindow.width = 1280;
        appWindow.height = 900;
        const size = [];
        tryVerify(() => {
            const now = [controller.plotWidth, controller.plotHeight, controller.residualPlotHeight];
            const settled = now.every((value, i) => value > 0 && value === size[i]);
            now.forEach((value, i) => size[i] = value);
            return settled;
        }, 5000, "The chart takes its size in the wider window");
    }
    function fitPopup(name) {
        // QObject ownership includes Popup objects outside the visual item tree.
        return Probe.visibleControl(appWindow, name);
    }
    function button() {
        return Ui.control(Probe, appWindow, "statusBar.fit.button");
    }
    function statusChi() {
        const area = Review.find(appWindow.contentItem, "statusBar.fit");
        return area ? Review.descendants(area).find(item => item.keyText === "χ²" && typeof item.valueText === "string") || null : null;
    }
    function canonicalStatus(value) {
        const normal = String(value).toLowerCase().replace(/[_ ]/g, "");
        return normal === "success" ? "done" : normal === "maxiterations" ? "maxiter" : normal === "stopped" ? "cancelled" : normal;
    }
    function near(actual, expected) {
        return Math.abs(actual - expected) <= Math.max(5e-10, 5e-9 * Math.abs(expected));
    }
    // A table shows a number of 1000 or more, or below 0.0001, with three significant digits (2.28×10⁻⁵), and any
    // other chi-square with two decimals.
    function shownNear(text, value) {
        const unit = value >= 1000 || value < 1e-4 ? Math.pow(10, Math.floor(Math.log10(value)) - 2) : .01;
        return Math.abs(Ui.numericText(text) - value) <= unit / 2 * (1 + 1e-9);
    }
    // The solver's trial steps stand beside its counted iterations: "10 + 6 trial".
    function shownIterations(expected) {
        const trial = Number(expected.multistart_probe_iterations || 0);
        return expected.iterations + (trial > 0 ? " + " + trial + " trial" : "");
    }
    // Every eighth project: all of them are too long for one function of a CI part.
    function share(first) {
        const rows = FitOracle.cases();
        verify(rows.length > 0 && rows.some(row => row.mode === "joint"), " gate 1 CLI oracle is nonempty and covers both single and joint");
        return rows.filter((row, i) => i % 8 === first);
    }
    function test_cli_fit_and_atomic_consumers_1_data() {
        return share(0);
    }
    function test_cli_fit_and_atomic_consumers_1(data) {
        checkFitAndConsumers(data);
    }
    function test_cli_fit_and_atomic_consumers_2_data() {
        return share(1);
    }
    function test_cli_fit_and_atomic_consumers_2(data) {
        checkFitAndConsumers(data);
    }
    function test_cli_fit_and_atomic_consumers_3_data() {
        return share(2);
    }
    function test_cli_fit_and_atomic_consumers_3(data) {
        checkFitAndConsumers(data);
    }
    function test_cli_fit_and_atomic_consumers_4_data() {
        return share(3);
    }
    function test_cli_fit_and_atomic_consumers_4(data) {
        checkFitAndConsumers(data);
    }
    function test_cli_fit_and_atomic_consumers_5_data() {
        return share(4);
    }
    function test_cli_fit_and_atomic_consumers_5(data) {
        checkFitAndConsumers(data);
    }
    function test_cli_fit_and_atomic_consumers_6_data() {
        return share(5);
    }
    function test_cli_fit_and_atomic_consumers_6(data) {
        checkFitAndConsumers(data);
    }
    function test_cli_fit_and_atomic_consumers_7_data() {
        return share(6);
    }
    function test_cli_fit_and_atomic_consumers_7(data) {
        checkFitAndConsumers(data);
    }
    function test_cli_fit_and_atomic_consumers_8_data() {
        return share(7);
    }
    function test_cli_fit_and_atomic_consumers_8(data) {
        checkFitAndConsumers(data);
    }
    function checkFitAndConsumers(data) {
        const expected = FitOracle.expected(data.path);
        verify(FitOracle.inputsMatchCli(data.path), " gate 1 every input byte is tied to the frozen CLI reference");
        open(data.path);
        verify(button().clickable, " gate 1 Start fitting enables every registered single or joint project");
        const project = Session.project;
        const before = FitOracle.bytes(project);
        const undo = Ui.control(Probe, appWindow, "appBar.button.undo");
        verify(undo !== null && !undo.enabled, " gate 3 app-bar Undo arrow is disabled before the first fit");
        verify(FitOracle.observe(project.fit), " gate 2 observer reaches actual fit-iteration notifications");
        Ui.click(test, Probe, appWindow, "statusBar.fit.button");
        tryVerify(() => project.fit !== undefined && project.fit.status !== "" && !project.fit.running, 20000, " gate 1 clicking Start fitting produces a stop status");
        tryVerify(() => project.fit.running === false, 20000, " gate 2 final delivery clears fitting state");
        compare(canonicalStatus(project.fit.status), expected.status.replace(/[_ ]/g, ""), " gate 1 GUI stop reason equals the CLI fit of the same project");
        compare(project.fit.iterations, shownIterations(expected), " gate 1 GUI iteration and trial counts equal the CLI fit");
        verify(shownNear(project.fit.goodnessOfFit.split("→").pop(), Number(expected.reduced_chi_square)), " gate 1 GUI chi-square equals frozen CLI fit within existing parity tolerance: " + project.fit.goodnessOfFit);
        verify(FitOracle.tableEqualsCli(project, data.path), " gates 1 4 every shown value free flag and e.s.d. equals the CLI fitted model");
        verify(FitOracle.freshCalculated(project), " gate 4 every final calculated bank equals a fresh calculation at the fitted state");
        const progress = FitOracle.progress().filter(i => i > 0);
        compare(progress, Array.from({
            length: Number(expected.iterations)
        }, (_, i) => i + 1), " gate 2 all accepted iterations notify exactly once and in order");
        verify(FitOracle.ownerThread(), " gate 2 every GUI progress notification runs on the owner thread");
        const chi = statusChi();
        verify(chi !== null && /→|->/.test(chi.valueText), " gate 4 status bar presents chi-square before to after");
        const chart = Review.find(Ui.page(appWindow), "chart") || Review.find(Ui.page(appWindow), "singleCrystal.chart");
        verify(chart !== null, " gate 4 final result reaches the visible production chart");
        const intensities = FitOracle.freshIntensities(project);
        if (intensities.length > 0) {
            const shown = Array.from(project.currentExperiment.singleCrystalReflections.calculated);
            verify(shown.length === intensities.length && shown.every((value, i) => near(value, intensities[i])), " gate 4 every reflection the crystal's chart takes equals a fresh fitted-state calculation");
        } else {
            const calc = ChartOracle.object(chart, "chart.series.calc");
            tryVerify(() => ChartOracle.points(calc).length > 0, 5000, " gate 4 final calculated curve is rendered");
            tryVerify(() => FitOracle.chartFresh(chart, project), 5000, " gate 4 every actually drawn calculated point equals a fresh fitted-state calculation");
        }
        verify(FitOracle.bankDeliveryWork(data.path, "fit").length > 0, " gate 7 actual owner delivery work is measured and reported for the existing latency ratchet");
        checkResultsPopup(expected);
        const dialog = fitPopup("fit.results");
        const close = dialog ? dialog.standardButton(Dialog.Ok) : null;
        verify(close !== null, " scope 9 finished popup has an actual close control");
        mouseClick(close);
        // Closing gives the focus back to the Fit button, so nothing else can hold it before.
        tryVerify(() => fitPopup("fit.results") === null, 3000, "The dialog of the fit has closed");
        verify(undo.enabled, " gate 3 completed fit enables the app-bar Undo arrow");
        checkRangeColours(data);
        Ui.click(test, Probe, appWindow, "appBar.button.undo");
        tryVerify(() => FitOracle.bytes(project) === before, 10000, " gate 3 app-bar Undo restores the whole pre-fit saved state");
        verify(!undo.enabled, " gate 3 single-level Undo is consumed after restoration");
        Ui.click(test, Probe, appWindow, "appBar.button.redo");
        // The project keeps the iterations of its fit, not the trial steps beside them.
        tryVerify(() => String(project.fit.iterations).split(" ")[0] === String(expected.iterations), 10000, "Redo brings the fit and its result back");
        if (!isSavedApart(data.path))
            checkReopened(expected, saveFit(expected));
    }
    // Too long for one data row of the CI (240 s): saved and opened again after a fit of its own.
    readonly property var savedApart: [ExampleRoots.fixed("pd-neut-tof_ho2bacuo5-wish/project")]
    function isSavedApart(path) {
        return savedApart.includes(ExampleRoots.fixedArchivePath(path));
    }
    function test_longest_fit_is_saved_and_opened_again_data() {
        const rows = FitOracle.cases().filter(row => isSavedApart(row.path));
        compare(rows.length, savedApart.length, "Every project saved apart is one of the reference");
        return rows;
    }
    function test_longest_fit_is_saved_and_opened_again(data) {
        const expected = FitOracle.expected(data.path);
        open(data.path);
        Ui.click(test, Probe, appWindow, "statusBar.fit.button");
        tryVerify(() => Session.project.fit !== undefined && Session.project.fit.status !== "" && !Session.project.fit.running, 60000, "The fit ends");
        tryVerify(() => fitPopup("fit.results") !== null, 5000, "The finished fit opens its results");
        mouseClick(fitPopup("fit.results").standardButton(Dialog.Ok));
        tryVerify(() => fitPopup("fit.results") === null, 3000, "The dialog of the fit has closed");
        checkReopened(expected, saveFit(expected));
    }
    function saveFit(expected) {
        tryVerify(() => !Session.project.calculating, 10000, "The project is calculated before it is saved");
        tryVerify(() => FitOracle.fitSettled(Session.project.fit), 5000, "The fit result writer releases Save As before the persisted-result check");
        const target = FitOracle.directory();
        verify(Session.saveAs(target), " gate 8 app save path writes its completed fit: " + Session.lastError);
        const result = FitOracle.savedResult(target);
        compare(Number(result.iterations), Number(expected.iterations), " gate 8 app save stores CLI iteration count");
        const reference = savedReference(expected);
        verify(near(Number(result.reduced_chi_square), reference.reduced_chi_square) && near(Number(result.prof_wr_factor), reference.rwp), " gate 8 app saved chi-square and Rwp equal the independently persisted CLI values");
        verify(Number(result.fitting_time) > 0, " gate 8 app persists a positive fit duration in seconds");
        return target;
    }
    function savedReference(expected) {
        return {
            reduced_chi_square: Number(expected.savedAgreement ? expected.savedAgreement.reduced_chi_square : expected.reduced_chi_square),
            rwp: Number(expected.savedAgreement ? expected.savedAgreement.prof_wr_factor : expected.rwp)
        };
    }
    function checkReopened(expected, target) {
        const reference = savedReference(expected);
        Session.closeProject();
        verify(Session.openProject(target), " gate 8 saved app fit reopens successfully: " + Session.lastError);
        compare(Number(Session.project.fit.iterations), Number(expected.iterations), " gate 8 reopening restores status-bar iterations");
        compare(canonicalStatus(Session.project.fit.status), canonicalStatus(expected.status), " gate 8 reopening restores the last-fit stop reason");
        verify(shownNear(Session.project.fit.goodnessOfFit.split("→").pop(), reference.reduced_chi_square), " gate 8 reopening restores final status-bar chi-square");
        tryVerify(() => fitPopup("fit.results") === null, 3000, "The dialog of the fit has closed");
        Ui.click(test, Probe, appWindow, "statusBar.fit.outcome");
        const shown = () => fitPopup("statusBar.fitResults");
        tryVerify(() => shown() !== null && shown().opened, 3000, "The status bar's outcome opens the saved result's two-table dialog");
        const reopened = shown();
        checkResultsPopup(Object.assign({}, expected, expected.savedAgreement, reference), reopened);
        mouseClick(reopened.standardButton(Dialog.Ok));
        verify(Ui.control(Probe, appWindow, "appBar.button.undo").enabled, " gate 8 reopened fit keeps app-bar Undo available");
        Ui.click(test, Probe, appWindow, "appBar.button.undo");
        verify(Session.save(), " gate 8 Undo can be saved through the app path");
        compare(Object.keys(FitOracle.savedResult(target)).length, 0, " gate 8 app Undo clears the persisted fit-result category");
    }
    function checkResultsPopup(expected, dialog = fitPopup("fit.results")) {
        verify(dialog !== null && dialog.visible, " scope 9 completed fit opens the actual fit-finished pop-up");
        const table = Review.find(dialog.contentItem, "fit.results.list");
        verify(table !== null && table.model, " scope 9 pop-up renders the fit-results metric table");
        const rows = Probe.rows(table.model);
        const extracting = FitOracle.extracting(Session.project);
        function metric(name) {
            const row = rows.find(row => row.metric === name);
            verify(row !== undefined, " scope 9 pop-up contains the declared " + name + " metric");
            return row.value;
        }
        // ADR-0114: a Pawley or Le Bail fit also counts the intensities it extracted.
        const extracted = rows.filter(row => /^[1-9][0-9]* \((Pawley, fitted|Le Bail, shared from the data)\)$/.test(row.value));
        compare(extracted.length, extracting ? 1 : 0, "The summary counts extracted intensities exactly for a Pawley or Le Bail fit");
        compare(rows.length - extracted.length, 4, "The fit summary contains only status, time, iterations and reduced chi-square besides");
        verify(!rows.some(row => row.metric === "Minimizer"), "The owner-retired minimizer row is absent from the summary");
        compare(PatternProof.fitRecord(Session.project).descent, expected.descent, "The retained producing descent equals the independent CLI minimizer provenance");
        compare(canonicalStatus(metric("Overall status")), canonicalStatus(expected.status), " scope 9 status equals independent CLI final result");
        const time = String(metric("Fitting time"));
        verify(/^[0-9]+(?:\.[0-9]+)? s$/.test(time) && Number(time.slice(0, -2)) > 0, "The fitting time is positive seconds with its unit beside the value");
        verify(PatternProof.fitRecord(Session.project).duration > 0, "The recorded duration remains positive in unrounded seconds");
        compare(Number(metric("Iterations")), Number(expected.iterations), " scope 9 iterations equal independent CLI final result");
        verify(shownNear(metric("Goodness-of-fit (reduced χ²)"), Number(expected.reduced_chi_square)), " scope 9 reduced chi-square equals independent CLI final result");
        const agreement = Review.find(dialog.contentItem, "fit.results.agreement");
        verify(agreement !== null && agreement.model, "The actual dialog renders the separate agreement-factor table");
        const factors = Probe.rows(agreement.model);
        const columns = Session.project.fit.results.agreement.columns;
        // A single crystal's fit is over F², and its weighted factor is named so.
        const crystal = FitOracle.freshIntensities(Session.project).length > 0;
        compare(columns[1].factor, crystal ? "wR(F²)" : "R<sub>wp</sub>", "The weighted factor reads the declared agreement column");
        function checkRwp(row, reference) {
            verify(row !== undefined, "Each global or bank Rwp retains its named agreement row");
            verify(Math.abs(Number(row.values[1]) - Number(reference) * 100) <= .005, "Displayed agreement Rwp equals the independent CLI fraction converted to percent at display precision: " + row.values[1] + " versus " + reference);
        }
        const banks = Object.keys(expected).filter(key => /^bank\..+\.rwp$/.test(key));
        const datasets = factors.filter(row => row.place >= 0);
        if (banks.length > 0) {
            compare(datasets.length, banks.length, "Agreement dataset rows exactly cover the independent CLI joint banks");
            // The pooled row of several crystals has its own test below.
            if (!crystal)
                checkRwp(factors.find(row => row.label === "All datasets"), expected.rwp);
            banks.forEach(key => checkRwp(datasets.find(row => row.label === key.slice(5, -4)), expected[key]));
        } else {
            compare(datasets.length, 1, "A single CLI fit retains its one named dataset");
            compare(factors.length, 1, "A single CLI fit omits the duplicate global agreement row");
            checkRwp(datasets[0], expected.rwp);
        }
    }

    function test_joint_crystals_show_their_pooled_factors() {
        // ADR-0045: the row of all datasets comes first, for crystals fitted together too.
        const path = ExampleRoots.fixed("sc-neut-tof_taurine-senju/project");
        const expected = FitOracle.expected(path);
        open(path);
        Ui.click(test, Probe, appWindow, "statusBar.fit.button");
        tryVerify(() => Session.project.fit && !Session.project.fit.running && Session.project.fit.iterations !== "", 20000, "The six crystals are fitted together");
        const first = Probe.rows(Session.project.fit.results.agreement)[0];
        compare(first.label, "All datasets", "The results of several crystals start with the row of all datasets");
        verify(Math.abs(Number(first.values[1]) - Number(expected.rwp) * 100) <= .005, "The pooled factor equals the command line's");
    }
    function test_producing_minimizer_survives_reopen_data() {
        return [
            {
                tag: "completed",
                cancelled: false,
                path: ExampleRoots.fixed("pd-neut-cwl_lbco-hrpt_start-2/project")
            },
            {
                tag: "cancelled",
                cancelled: true,
                path: ExampleRoots.fixed("pd-neut-tof_ncaf-wish-5bank_start-fullprof/project")
            }
        ];
    }
    function test_producing_minimizer_survives_reopen(data) {
        const expected = FitOracle.expected(data.path);
        open(data.path);
        mouseClick(button(), button().width / 2, button().height / 2, Qt.LeftButton, Qt.NoModifier, 0);
        if (data.cancelled) {
            verify(Session.project.fit.running, " gate 8 cancelled provenance witness starts the actual fit");
            tryVerify(() => Number(Session.project.fit.iterations) > 0 && Session.project.fit.running, 20000, "The cancelled historical-result witness reaches an accepted iteration before requesting a partial result");
            mouseClick(button(), button().width / 2, button().height / 2, Qt.LeftButton, Qt.NoModifier, 0);
        }
        tryVerify(() => Session.project.fit && !Session.project.fit.running && Session.project.fit.iterations !== "", 20000, " gate 8 historical provenance starts with a delivered terminal result");
        if (data.cancelled)
            compare(canonicalStatus(Session.project.fit.status), "cancelled", " gate 8 provenance exercises a cancelled partial result");
        const dialog = fitPopup("fit.results");
        verify(dialog !== null && dialog.visible, " gate 8 terminal result opens the real Popup QObject");
        const before = Probe.rows(Session.project.fit.results);
        const producing = PatternProof.fitRecord(Session.project).descent;
        compare(producing, expected.descent, "The producing descent in the completed or cancelled record matches the independent CLI input");
        const beforeAgreement = Probe.rows(Session.project.fit.results.agreement);
        mouseClick(dialog.standardButton(Dialog.Ok));
        const changed = expected.minimizer.includes("(fast_descent)") ? "ladder" : "fast_descent";
        Session.project.analysis.descent = changed;
        compare(Session.project.analysis.descent, changed, " gate 8 setting change reaches the current Analysis model");
        compare(JSON.stringify(Probe.rows(Session.project.fit.results)), JSON.stringify(before), " gate 8 editing current minimizer changes no completed or cancelled historical metric");
        compare(JSON.stringify(Probe.rows(Session.project.fit.results.agreement)), JSON.stringify(beforeAgreement), "Editing current minimizer settings changes no historical bank or phase agreement cell");
        tryVerify(() => FitOracle.fitSettled(Session.project.fit), 5000, "The fit's record is written before Save As");
        const target = FitOracle.directory();
        // A save asked for straight after a change waits until the change is calculated, then writes.
        Session.saveAs(target);
        tryVerify(() => !Session.project.modified && Object.keys(FitOracle.savedResult(target)).length > 0, 10000, " gate 8 completed and cancelled results save after a minimizer edit");
        // ADR-0036: a save rounds the values, and the open project takes them as a reopen reads them.
        tryVerify(() => !Session.project.calculating, 10000, "The saved values are calculated");
        const saved = Probe.rows(Session.project.fit.results), file = FitOracle.savedResult(target);
        Session.closeProject();
        verify(Session.openProject(target), " gate 8 edited minimizer and historical result reopen together");
        compare(Session.project.analysis.descent, changed, " gate 8 reopened settings preserve the changed minimizer control");
        const after = Probe.rows(Session.project.fit.results);
        compare(PatternProof.fitRecord(Session.project).descent, producing, "Reopening keeps the historical producing descent despite changed current minimizer settings");
        // The file's factors are those of the rounded values, so they may differ from the fit's in the last digit.
        const agreement = Probe.rows(Session.project.fit.results.agreement);
        compare(JSON.stringify(agreement.map(row => row.label)), JSON.stringify(beforeAgreement.map(row => row.label)), "Reopening gives the same rows of agreement factors");
        ["prof_r_factor", "prof_wr_factor", "prof_wr_expected", "prof_cr_factor", "prof_cwr_factor"].forEach((name, i) => verify(Math.abs(Number(agreement[0].values[i]) - 100 * Number(file[name])) <= .0051, "Reopening shows the saved file's " + name + ": " + agreement[0].values[i] + " versus " + file[name]));
        saved.forEach(row => {
            const retained = after.find(value => value.metric === row.metric);
            verify(retained !== undefined, " gate 8 reopening retains each named historical result row");
            compare(retained.value, row.value, " gate 8 reopening gives each historical metric of the saved project");
        });
    }
    function test_early_stop_reasons_data() {
        return FitOracle.stopCases();
    }
    function test_early_stop_reasons(data) {
        const expected = FitOracle.expected(data.path);
        verify(FitOracle.inputsMatchCli(data.path), " gate 1 stop-case inputs are tied to actual author-time CLI fits");
        openUrl(FitOracle.copied(data.path));
        verify(button().clickable, " valid CLI fixture enables the actual Start fitting control");
        Ui.click(test, Probe, appWindow, "statusBar.fit.button");
        tryVerify(() => Session.project.fit && !Session.project.fit.running && Session.project.fit.iterations !== "", 20000, " gate 2 early-stop fit reaches final delivery");
        compare(canonicalStatus(Session.project.fit.status), canonicalStatus(expected.status), " gate 1 MaxIter and NoStep equal independently committed CLI stop reasons");
        verify(FitOracle.tableEqualsCli(Session.project, data.path), " gate 4 early-stop parameter values and errors equal independent CLI values");
        const stop = Ui.control(Probe, appWindow, "statusBar.fit.outcome");
        const chi = statusChi();
        verify(stop !== null && chi !== null && /→|->/.test(chi.valueText), " gate 4 early-stop status accompanies chi-square before to after");
        compare(canonicalStatus(stop.valueText), canonicalStatus(expected.status), " gate 4 status bar names the actual MaxIter or NoStep stop reason");
        checkResultsPopup(expected);
    }
    function test_scan_modes_are_disabled_data() {
        return [
            {
                tag: "sequential",
                mode: "sequential"
            },
            {
                tag: "independent",
                mode: "independent"
            }
        ];
    }
    function test_scan_modes_are_disabled(data) {
        open("tests/fixtures/e04_t5/" + data.mode);
        verify(!button().clickable, " gate 5 scan modes keep Start fitting disabled");
        // Before: a tooltip that did not say why. These scans have two template experiments.
        compare(button().ToolTip.text, "A scan fits one template experiment against each file; this project has 2 experiments", "The unavailable Fit button says why this scan cannot run");
        compare(Session.project.fit.unavailableReason, button().ToolTip.text, "The button shows the fit's own reason");
    }
    function test_cancel_and_blocked_edits() {
        open(ExampleRoots.fixed("pd-neut-tof_ncaf-wish-5bank_start-fullprof/project"));
        const project = Session.project;
        const before = FitOracle.bytes(project);
        const parameter = Probe.rows(project.parameters).find(row => row.free).parameter;
        const value = parameter.value;
        // No time-based waits. Fitting state is set synchronously by the actual button action.
        mouseClick(button(), button().width / 2, button().height / 2, Qt.LeftButton, Qt.NoModifier, 0);
        verify(project.fit.running === true, " gate 3 fitting state is entered before processing its final queued delivery");
        compare(button().valueText, "Stop", "The active fit button offers the existing stop action");
        parameter.value = value * 1.13;
        compare(parameter.value, value, " gate 6 fitted-input writes through GUI models are blocked while fitting");
        tryVerify(() => Number(project.fit.iterations) > 0 && project.fit.running, 20000, "The stop-and-Undo witness reaches an accepted iteration before requesting a partial result");
        mouseClick(button(), button().width / 2, button().height / 2, Qt.LeftButton, Qt.NoModifier, 0);
        tryVerify(() => project.fit.running === false, 20000, " gate 3 Cancel fitting reaches final delivery");
        compare(canonicalStatus(project.fit.status), "cancelled", " gate 3 partial result is labelled Cancelled");
        verify(FitOracle.freshCalculated(project), " gate 3 cancelled partial result and chart calculations agree");
        const chi = statusChi();
        verify(chi !== null && /→|->/.test(chi.valueText) && canonicalStatus(Ui.control(Probe, appWindow, "statusBar.fit.outcome").valueText) === "cancelled", " gate 3 Cancelled stop reason appears beside chi-square before to after");
        const popup = fitPopup("fit.results");
        verify(popup !== null && popup.visible, " scope 9 a cancelled partial result opens the final results dialog");
        mouseClick(popup.standardButton(Dialog.Ok));
        verify(Ui.control(Probe, appWindow, "appBar.button.undo").enabled, " gate 3 cancelled fit enables the app-bar Undo arrow");
        Ui.click(test, Probe, appWindow, "appBar.button.undo");
        tryVerify(() => FitOracle.bytes(project) === before, 10000, " gate 3 Undo restores the pre-cancel project byte-for-byte");
    }
    function test_calculation_only_refusal_dialog() {
        open(ExampleRoots.fixed("pd-xray-cwl_lif/project"));
        const before = FitOracle.modelValues(Session.project);
        // Before: a click was refused in a message. Now Fit is off and its tooltip says why (2026-11-10).
        verify(!button().clickable, " gate 5 a project without measured data cannot be fitted");
        compare(button().ToolTip.text, "A fit needs measured data: no experiment in this project has any", " gate 5 the button says why");
        Ui.click(test, Probe, appWindow, "statusBar.fit.button");
        const error = fitPopup("fit.error");
        verify(error === null || !error.visible, " gate 5 a click on the button that is off does nothing");
        compare(FitOracle.modelValues(Session.project), before, " gate 5 refusal preserves all saved model bytes");
        const results = fitPopup("fit.results");
        verify(results === null || !results.visible, " scope 9 refusal never opens a fit-finished pop-up");
        verify(!Ui.control(Probe, appWindow, "appBar.button.undo").enabled, " gate 5 refused fit creates no Undo state");
    }
    function test_failed_fit_dialog() {
        const reference = FitOracle.refusalCase();
        verify(reference.path !== undefined && reference.record.status === "error", " gate 5 failed-fit fixture is backed by an actual CLI error");
        open(reference.path);
        verify(button().clickable, " gate 5 a loaded measured single project reaches the actual fit attempt");
        const before = FitOracle.bytes(Session.project);
        Ui.click(test, Probe, appWindow, "statusBar.fit.button");
        // With nothing free, Fit offers Auto fit (the owner, 2026-12-14); Cancel leaves the project as it is.
        tryVerify(() => fitPopup("statusBar.fit.autoDialog") !== null && fitPopup("statusBar.fit.autoDialog").visible, 5000, " gate 5 Fit with nothing free offers Auto fit");
        fitPopup("statusBar.fit.autoDialog").reject();
        tryVerify(() => fitPopup("statusBar.fit.autoDialog") === null || !fitPopup("statusBar.fit.autoDialog").visible, 5000, " gate 5 Cancel closes the offer");
        Session.project.fit.start();
        tryVerify(() => {
            const error = fitPopup("fit.error");
            return error !== null && error.visible && error.message.length > 0;
        }, 10000, " gate 5 failed fit displays its reason in the actual message dialog");
        const error = fitPopup("fit.error");
        compare(reference.reason, "no free parameters", " gate 5 the command line refuses the same project for the same reason");
        verify(String(error.message).includes("Select at least one free parameter"), " gate 5 the dialog names what is missing");
        compare(FitOracle.bytes(Session.project), before, " gate 5 failed fit preserves all saved model bytes");
        const results = fitPopup("fit.results");
        verify(results === null || !results.visible, " scope 9 a failed fit never opens a successful fit-finished popup");
        verify(!Ui.control(Probe, appWindow, "appBar.button.undo").enabled, " gate 5 failed fit leaves no app-bar Undo entry");
    }
    function test_animated_zoom_matches_instant_data() {
        return [
            {
                tag: "rectangle",
                action: "rectangle"
            },
            {
                tag: "wheel",
                action: "wheel"
            },
            {
                tag: "reset",
                action: "reset"
            }
        ];
    }
    function test_animated_zoom_matches_instant(data) {
        open(ExampleRoots.fixed("pd-neut-cwl_lab6-echidna_fcj-asymmetry/project"));
        const chart = Review.find(Ui.page(appWindow), "chart");
        const controller = FitOracle.controller(chart);
        verify(controller !== null, " scope 8 animated zoom exercises the production chart controller");
        wideWindow(controller);
        const axis = ChartOracle.object(chart, "chart.axis.x");
        const left = axis.min, right = axis.max, span = right - left;
        const yAxis = ChartOracle.object(chart, "chart.axis.y");
        const bottom = yAxis.min, top = yAxis.max, ySpan = top - bottom;
        let targetBottom = top - (.85 * controller.plotHeight / controller.plotHeight) * ySpan;
        let targetTop = top - (.15 * controller.plotHeight / controller.plotHeight) * ySpan;
        let targetLeft = left + (.2 * controller.plotWidth / controller.plotWidth) * span, targetRight = left + (.8 * controller.plotWidth / controller.plotWidth) * span;
        if (data.action === "reset") {
            controller.zoomTo(.2 * controller.plotWidth, .8 * controller.plotWidth, .15 * controller.plotHeight, .85 * controller.plotHeight);
            tryVerify(() => axis.min === targetLeft && axis.max === targetRight, 5000, " scope 8 reset starts from the independently specified nontrivial zoom range");
            targetLeft = left;
            targetRight = right;
            targetBottom = bottom;
            targetTop = top;
        }
        const startLeft = axis.min, startRight = axis.max;
        // Every range the axis takes is followed, as a busy machine may draw none of those in between.
        let between = false;
        const follow = () => between = between || (axis.min !== startLeft && axis.min !== targetLeft) || (axis.max !== startRight && axis.max !== targetRight);
        axis.minChanged.connect(follow);
        axis.maxChanged.connect(follow);
        verify(FitOracle.observePresentation(controller), " scope 8 animated frames are measured on the actual owner delivery path");
        if (data.action === "rectangle")
            controller.zoomTo(.2 * controller.plotWidth, .8 * controller.plotWidth, .15 * controller.plotHeight, .85 * controller.plotHeight);
        else if (data.action === "wheel") {
            // Prior instant wheel formula (ADR-0017): one notch scales the span by 0.8.
            const factor = Math.pow(.8, 120 / 120);
            const anchor = left + (.25 * controller.plotWidth / controller.plotWidth) * span;
            targetLeft = anchor - (anchor - left) * factor;
            targetRight = anchor + (right - anchor) * factor;
            const instantY = FitOracle.instantFittedY(Session.project, targetLeft, targetRight);
            targetBottom = instantY.min;
            targetTop = instantY.max;
            controller.wheelAt(.25 * controller.plotWidth, 120);
        } else
            mouseClick(ChartOracle.object(chart, "chart.toolbar.reset"));
        let ended = false;
        for (let frame = 0; frame < 180 && !ended; ++frame) {
            verify(waitForRendering(appWindow.contentItem, 5000), " scope 8 zoom progress is observed in rendered frames without sleeping");
            ended = axis.min === targetLeft && axis.max === targetRight && yAxis.min === targetBottom && yAxis.max === targetTop;
        }
        axis.minChanged.disconnect(follow);
        axis.maxChanged.disconnect(follow);
        verify(between, " scope 8 zoom passes through ranges between its start and its end instead of an instant range jump");
        verify(ended, " scope 8 animation ends at exactly the prior instant zoom ranges");
        verify(FitOracle.pointsEqualInstant(chart, Session.project, targetLeft, targetRight), " scope 8 regression against the instant path preserves every final decimated point exactly");
        for (const family of ["chart.series.calc", "chart.series.bragg."]) {
            const series = Render.series(chart).find(item => String(item.objectName).startsWith(family) && item.count > 1);
            verify(series !== undefined, "The exact-point observer control reaches real calculated and per-structure tick series");
            const index = Array.from({
                length: series.count
            }, (_, i) => i).find(i => isFinite(series.at(i).x) && isFinite(series.at(i).y));
            verify(index !== undefined, "The observer mutation addresses a finite real point");
            const point = series.at(index);
            series.replace(index, point.x + 0.25, point.y);
            verify(!FitOracle.pointsEqualInstant(chart, Session.project, targetLeft, targetRight), "The exact-point observer rejects a changed calculated or Bragg coordinate");
            series.replace(index, point.x, point.y);
            verify(FitOracle.pointsEqualInstant(chart, Session.project, targetLeft, targetRight), "Restoring the actual point restores exact instant-path equality");
        }
        verify(FitOracle.bankDeliveryWork(ExampleRoots.fixed("pd-neut-cwl_lab6-echidna_fcj-asymmetry/project"), "zoom-" + data.action).length > 0, " scope 8 animated presentation work is reported for the  median ratchet");
    }
    // ADR-0152: U, V and W are red where the Gaussian width squared is not positive in the measured range, only the
    // negative ones of them when there are any.
    function badWidth(rows, path) {
        const at = path.match(/^experiments?(?:\[(.*)\])?\.instrument_profile\.broad_gauss_[uvw]$/);
        if (!at)
            return false;
        const [u, v, w] = ["u", "v", "w"].map(name => rows.find(row => row.path === path.slice(0, -1) + name).parameter.value);
        const own = ({
                u: u,
                v: v,
                w: w
            })[path.slice(-1)];
        if (own >= 0 && Math.min(u, v, w) < 0)
            return false;
        const experiment = Probe.rows(Session.project.experiments).find(row => at[1] === undefined || row.name === at[1]).experiment || Session.project.currentExperiment;
        const range = experiment.measuredRange;
        return Array.from({
            length: 2001
        }, (_, i) => Math.tan((range.minimum + (range.maximum - range.minimum) * i / 2000) * Math.PI / 360)).some(t => u * t * t + v * t + w <= 0);
    }
    function checkRangeColours(data) {
        const expected = FitOracle.fittedRangeRows(Session.project, data.path);
        verify(expected.length > 0, " scope 11 independent CLI fixtures include fitted rows with declared ranges");
        const table = Ui.control(Probe, appWindow, "parameters.list");
        verify(table !== null, " scope 11 actual Analysis parameter table is rendered");
        Ui.scrollIntoView(table);
        verify(waitForPolish(appWindow, 2000), " scope 11 actual table layout settles before inspecting colors");
        const rows = Probe.rows(table.model);
        const model = FitOracle.rawParameters(Session.project);
        let outside = 0, inside = 0;
        expected.forEach(reference => {
            const actual = model[reference.path];
            verify(actual !== undefined && near(actual.value, reference.value), " scope 11 every fitted CLI value remains intact, including symmetry followers");
            compare(actual.independent, reference.independent, " scope 11 actual parameter freedom equals the independent crysta symmetry map");
            const index = rows.findIndex(row => row.path === reference.path);
            if (!reference.independent) {
                compare(index, -1, " scope 11 ADR-0019 symmetry followers have no Analysis table row");
                return;
            }
            const item = index < 0 ? Probe.rows(Session.project.parameters).find(row => row.path === reference.path) : undefined;
            if (item !== undefined && item.parameter.sharedFollower) {
                // Values shared by several datasets have one row, the first dataset's.
                const name = reference.path.replace(/^[^.]*\./, "");
                verify(rows.some(row => row.path !== reference.path && row.path.replace(/^[^.]*\./, "") === name && near(row.parameter.value, reference.value)), "The shared value has the row of its first dataset: " + reference.path);
                return;
            }
            if (reference.unused) {
                // ADR-0114: extracted intensities come neither from the atoms nor from the scale, which keep their
                // values and flags in the file.
                compare(index, -1, "The table leaves out what an extracted structure does not use: " + reference.path);
                return;
            }
            verify(index >= 0, " scope 11 every independent fitted CLI identity is present in the table: " + reference.path);
            verify(near(rows[index].parameter.value, reference.value), " scope 11 out-of-range fitted values are retained at CLI precision");
            table.forceLayout();
            table.positionViewAtIndex(index, ListView.Center);
            tryVerify(() => Review.find(table, "parameters.value." + index) !== null, 2000, " scope 11 scrolling instantiates every actual fitted value cell");
            const cell = Review.find(table, "parameters.value." + index);
            tryVerify(() => (String(cell.color).toLowerCase() === String(Style.Colors.red).toLowerCase()) === (reference.outside || badWidth(rows, reference.path)), 2000, " scope 11 value text is red exactly for fitted rows outside ParameterSpec.range, or whose width is not positive: " + reference.path);
            if (reference.outside) {
                rangeTooltip(cell);
                const field = createTemporaryObject(rangeField, appWindow.contentItem, {
                    item: rows[index].parameter,
                    x: 10,
                    y: 10
                });
                verify(field !== null, "The outside-range CLI parameter also reaches the standalone field");
                compare(field.color, Style.Colors.red, "Standalone and table consumers both colour retained outside-range values red");
                rangeTooltip(field);
                field.destroy();
                ++outside;
            } else
                ++inside;
        });
        verify(inside > 0, " scope 11 in-range fitted rows provide the non-red control");
        // Before: Co1 of cosio-d20_start-1, whose fit now ends above zero.
        if (data.path.includes("yap-spodi_3k"))
            verify(outside > 0 && expected.some(row => row.path.endsWith(".adp_iso") && row.value < 0 && row.outside), " scope 11 a displacement the command line fits below zero is the out-of-range witness");
    }
    function residualEntryColours(text, palette) {
        const entry = text.split(/<br\s*\/?\s*>/i).find(line => Probe.plainText(line).startsWith("meas − calc:"));
        if (!entry)
            return false;
        const spans = [], pattern = /<span style="color:(#[0-9a-f]{6})">([^<]*)<\/span>/ig;
        let match;
        while ((match = pattern.exec(entry)) !== null)
            spans.push(match);
        return spans.length === 3 && spans[0][2] === "meas" && spans[1][2] === "calc" && spans[2][2].startsWith(": ") && [palette.measured[0], palette.total_calculation, palette.difference].every((colour, i) => spans[i][1].toLowerCase() === colour.toLowerCase());
    }
    function test_hover_readout_data() {
        return [
            {
                tag: "data",
                pane: 0
            },
            {
                tag: "residual",
                pane: 2
            },
            {
                tag: "bragg",
                pane: 1
            }
        ];
    }
    function test_hover_readout(data) {
        open(ExampleRoots.fixed("pd-neut-cwl_lbco-hrpt_start-2/project"));
        const chart = Review.find(Ui.page(appWindow), "chart");
        verify(chart !== null, " gate 6 hover reaches the production pattern chart");
        const controller = FitOracle.controller(chart);
        verify(controller !== null, " gate 6 hover reaches actual chart controller");
        wideWindow(controller);
        const r = FitOracle.hoverReference(controller, Session.project, data.pane);
        verify(r.x !== undefined, " gate 6 independent source row and signed Miller indices exist");
        const height = data.pane === 2 ? controller.residualPlotHeight : data.pane === 1 ? 100 : controller.plotHeight;
        const low = data.pane === 1 ? 0 : data.pane === 2 ? controller.residualMin : controller.yMin;
        const high = data.pane === 1 ? 1 : data.pane === 2 ? controller.residualMax : controller.yMax;
        const y = data.pane === 2 ? r.resid : r.y;
        const text = controller.hoverReadout((r.x - controller.xMin) / (controller.xMax - controller.xMin) * controller.plotWidth, (high - y) / (high - low) * height, data.pane, height);
        if (data.pane === 1) {
            verify(text.includes(r.name) && text.includes(r.hkl), " gate 6 Bragg read-out shows structure and independently loaded signed Miller tuple");
        } else {
            ["meas:", "bkg:", "calc:", "meas − calc:"].forEach(label => verify(Probe.plainText(text).includes(label), " gate 6 data and residual hover show each required series quantity"));
            [r.x, r.meas, r.bkg, r.calc, r.resid].forEach(value => verify(Probe.plainText(text).includes(Number(value).toLocaleString("en-US", {
                    minimumFractionDigits: 2,
                    maximumFractionDigits: 2
                })), " gate 6 every displayed hover number equals its independent source row at read-out precision"));
            // ADR-0017's Main palette, the default one.
            const palette = {
                measured: ["#618EC8"],
                total_calculation: "#E5533D",
                background: "#8A8A8A",
                difference: "#737373"
            };
            [palette.measured[0], palette.total_calculation, palette.background].forEach(color => verify(text.toLowerCase().includes(color.toLowerCase()), "Every tooltip operand uses its approved palette colour, matching the axis title"));
            verify(residualEntryColours(text, palette), "The residual tooltip entry independently colours meas, calc and its numerical value with their approved operand and difference colours");
            const residual = text.split(/<br\s*\/?\s*>/i).find(line => Probe.plainText(line).startsWith("meas − calc:"));
            for (const colour of [palette.total_calculation, palette.difference]) {
                const corrupted = residual.replace(new RegExp(colour, "i"), palette.background);
                verify(!residualEntryColours(text.replace(residual, corrupted), palette), "Wrong residual operand or value colour is rejected even when the other tooltip entries retain all correct colours");
            }
            verify(!/Imeas|Icalc|Ibkg/.test(text), "Tooltips contain no retired I-prefixed quantity names");
        }
    }
}
