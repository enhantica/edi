// SPDX-License-Identifier: BSD-3-Clause
// live_examples: The WISH check compares the live order against the fixed fixture order.
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/RenderedTable.js" as Render
import "../../unit/app/UiInteraction.js" as Ui

TestCase {
    id: test
    name: "ExperimentDisplay"
    when: windowShown
    property var app
    property var oldSettings
    readonly property string cli: ExampleRoots.fixed("")
    readonly property string heidi: "sc-neut-cwl_tb2ti2o7-heidi"
    readonly property string lbco: "pd-neut-cwl_lbco-hrpt"
    readonly property string wish: "pd-neut-tof_ncaf-wish"

    Component {
        id: application
        Main { width: 1440; height: 900; visible: true }
    }

    function init() {
        oldSettings = [Preferences.chartHiddenRange, Preferences.patternMeasuredStyle,
                       Preferences.singleCrystalMeasuredStyle, Preferences.patternYScale];
        app = application.createObject(null);
        verify(app !== null, "The acceptance case opens the production window");
    }

    function cleanup() {
        Session.closeProject();
        if (app) {
            app.close();
            app.destroy();
        }
        Preferences.chartHiddenRange = oldSettings[0];
        Preferences.patternMeasuredStyle = oldSettings[1];
        Preferences.singleCrystalMeasuredStyle = oldSettings[2];
        Preferences.patternYScale = oldSettings[3];
    }

    function path(name) {
        return cli + name + "/project";
    }

    function open(location) {
        verify(Session.openProject(location), "The application opens the authored project: " + Session.lastError);
        tryVerify(() => app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted, 10000,
                  "All workflow pages finish their initial publication");
        return Session.project;
    }

    function page(name) {
        Ui.click(test, Probe, app, "appBar.tab." + name);
        Ui.waitForWorkflowPage(test, app);
        const viewportItem = Ui.page(app);
        if (name === "home") {
            verify(viewportItem.onHome, "The selected viewport shows Home");
            return viewportItem;
        }
        const selected = viewportItem.item;
        verify(selected && selected.current, "The selected workflow page is loaded and current: " + name);
        return selected;
    }

    function sidebar() {
        Ui.click(test, Probe, app, "sideBar.tab.basic");
    }

    function test_calculation_range_is_powder_only() {
        const controls = [[heidi + "_simulation", false], ["pd-neut-cwl_lbco_simulation", true]];
        const seen = [];
        for (const [name, powder] of controls) {
            const project = open(Probe.repoUrl(path(name)));
            verify(project.currentExperiment.calculationOnly, "Both cases are calculation-only projects");
            const experiment = page("experiment");
            sidebar();
            const groups = Render.descendants(experiment.displayedSidebarItem).filter(item =>
                item.visible && item.titleArea && (item.categoryId === "data_range" ||
                                                  item.title === "Calculation range"));
            if (powder && groups.length === 1) {
                Ui.expandGroup(test, Probe, app, groups[0].objectName);
                const minimum = Ui.find(groups[0], "range.minimum", true);
                verify(minimum !== null && minimum.editable,
                       "The powder calculation range keeps its editable lower endpoint");
            }
            seen.push(groups.length);
            Session.closeProject();
        }
        compare(seen, [0, 1], "Only a simulated powder experiment shows Calculation range");
    }

    function test_tabs_have_content_data() {
        return JSON.parse(Probe.readReferenceFile("workflow-tabs.json")).fixtures;
    }

    function test_tabs_have_content(data) {
        const project = open(Probe.repoUrl(path(data.name)));
        tryVerify(() => !project.calculating, 15000, "The tab census starts with a settled project");
        compare(project.currentExperiment.calculationOnly, !data.measured,
                "The census visits the claimed measured or simulated experiment");
        compare(project.currentExperiment.sampleForm === ExperimentViewModel.Powder, data.powder,
                "The census visits the claimed powder or single-crystal experiment");
        const inventory = JSON.parse(Probe.readReferenceFile("workflow-tabs.json")).pages;
        const problems = [];
        for (const [name, tabs] of Object.entries(inventory)) {
            const shown = page(name);
            for (const [area, entries] of Object.entries(tabs)) {
                for (const tab of entries) {
                    const button = area === "main" && shown.pageViewItem
                        ? Array.from(shown.pageViewItem.tabs).find(item => item.objectName === tab.object)
                        : findChild(shown, tab.object);
                    const label = name + "/" + area + "/" + tab.key;
                    if (!button) {
                        problems.push(label + " is missing");
                        continue;
                    }
                    const experimentTools = area === "sidebar" && name === "experiment" && tab.key === "tools";
                    const analysisSettings = area === "sidebar" && name === "analysis" && tab.key === "settings";
                    // A powder lists its reflections on Info, also those of a pattern calculated without data
                    // (ADR-0086). A crystal's are on Extra, which leaves its Info empty (ADR-0118).
                    const experimentInfo = area === "sidebar" && name === "experiment" && tab.key === "info";
                    const emptyExperimentInfo = experimentInfo && !data.powder;
                    const invites = tab.invites_ideas || emptyExperimentInfo;
                    const measuredComparison = area === "main" && tab.key === "meascalc";
                    const unavailable = (experimentTools || analysisSettings || measuredComparison) && !data.measured;
                    const fitOrScanView = area === "main" && ["correlations", "stacked", "map", "evolution"].includes(tab.key);
                    if (unavailable && button.enabled)
                        problems.push(label + " is enabled despite having no measured data");
                    if (((tab.required && !fitOrScanView) || invites) && !unavailable &&
                        (!button.enabled || !button.visible))
                        problems.push(label + " is required for this fixture and must be visible and enabled");
                    if (!button.enabled || !button.visible || unavailable)
                        continue;
                    Ui.click(test, Probe, app, tab.object);
                    if (area === "sidebar") {
                        tryVerify(() => shown.displayedSidebarItem &&
                                  shown.displayedSidebarItem.objectName === "sideBar.content." + tab.key,
                                  2500, label + " opens its own sidebar content");
                        const content = shown.displayedSidebarItem;
                        const invite = Render.descendants(content).find(
                            item => item.objectName === "sideBar.note.invite" && item.visible);
                        if (invites && (!invite || !/href=["']idea["']/.test(invite.text)))
                            problems.push(label + " is missing its visible invitation and feedback link");
                        if (!invites && invite)
                            problems.push(label + " offers an invitation in place of its applicable groups");
                        if (experimentInfo && data.powder && !Ui.groupNames(content).includes("refln"))
                            problems.push(label + " is missing the reflections of the pattern");
                        if (experimentTools && data.measured && !Ui.groupNames(content).includes("k_search"))
                            problems.push(label + " is missing the available k-vector search group");
                    } else {
                        tryVerify(() => button.checked && shown.displayedMainItem !== null, 2500,
                                  label + " opens its own main content");
                    }
                }
            }
        }
        compare(problems, [], "Every workflow tab has availability appropriate to its actual content");
    }

    function test_open_tools_returns_to_main_when_it_loses_content() {
        const location = SettingsProof.copyProject(Probe.repoUrl(path(lbco)));
        const single = Probe.readFile(path(heidi + "_simulation") + "/experiments/heidi.edi");
        verify(single.includes("tb2ti2o7 4"), "The simulated crystal fixture supplies an explicit structure link");
        verify(SettingsProof.write(location, "experiments/z_heidi.edi", single.replace("tb2ti2o7 4", "lbco 4")),
               "The project has both experiment types under the same structure");
        const project = open(location);
        compare(project.experiments.count, 2, "The mixed project opens with both authored experiments");
        project.currentExperimentIndex = 0;
        const experiment = page("experiment");
        Ui.click(test, Probe, app, "sideBar.tab.tools");
        tryVerify(() => experiment.displayedSidebarItem?.objectName === "sideBar.content.tools",
                  2500, "The powder Tools tab is initially offered and selected");
        project.currentExperimentIndex = 1;
        tryCompare(project.currentExperiment, "sampleForm", ExperimentViewModel.SingleCrystal, 3000,
                   "Changing the experiment enters the actual single-crystal setup");
        tryVerify(() => experiment.basicShown, 3000,
                  "An open tab that became empty returns to the Main sidebar");
    }

    function pattern(experiment = page("experiment")) {
        let chart;
        tryVerify(() => {
            chart = Render.descendants(experiment).find(item =>
                item.objectName === "chart" && item.shown && item.visible &&
                item.experiment === Session.project.currentExperiment);
            return chart !== undefined && findChild(chart, "chart.axis.y") !== null;
        }, 5000, "The actual Pattern view is ready for the selected experiment");
        return chart;
    }

    function measuredExtrema(block) {
        const lines = block.trim().split(/\r?\n/);
        const first = lines.findIndex(line => line.startsWith("_data."));
        verify(first >= 0, "The raw bank block has its authored measured data loop");
        let row = first;
        while (row < lines.length && lines[row].startsWith("_data."))
            ++row;
        const tags = lines.slice(first, row).map(line => line.trim());
        const intensity = tags.indexOf("_data.intensity_meas");
        const uncertainty = tags.indexOf("_data.intensity_meas_su");
        verify(intensity >= 0 && uncertainty >= 0, "The measured loop names its values and uncertainties");
        let low = Infinity;
        let high = -Infinity;
        let uncertaintyLow = Infinity;
        for (; row < lines.length; ++row) {
            const columns = lines[row].trim().split(/\s+/);
            if (columns.length !== tags.length)
                break;
            const y = Number(columns[intensity]);
            const su = Number(columns[uncertainty]);
            low = Math.min(low, y);
            high = Math.max(high, y);
            uncertaintyLow = Math.min(uncertaintyLow, y - su);
        }
        verify([low, high, uncertaintyLow].every(Number.isFinite) && high > low,
               "The raw bank has a finite uncertainty edge and a nonzero intensity span");
        return {low, high, uncertaintyLow};
    }

    function test_wish_axis_padding_matches_drawn_samples() {
        const fixed = ["wish_1_10", "wish_2_9", "wish_3_8", "wish_4_7", "wish_5_6"];
        verifyWishAxis(path(wish), fixed);
        Session.closeProject();
        verifyWishAxis(ExampleRoots.liveCli(wish + "/project"), fixed.slice().reverse());
    }

    function verifyWishAxis(location, names) {
        Preferences.chartHiddenRange = "fit";
        Preferences.patternYScale = "linear";
        const root = Qt.resolvedUrl("../../../");
        const raw = SettingsProof.text(root, location + "/experiments/wish.edi");
        const blocks = new Map(raw.split(/^data_/m).slice(1).map(block => [block.split(/\s/, 1)[0], block]));
        compare(Array.from(blocks.keys()), names, "The observation file keeps its five WISH banks in the authored order: " + location);
        const styles = ["band", "line", "points", "linePoints"];
        const project = open(SettingsProof.childUrl(root, location));
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        Ui.waitForWorkflowPage(test, app);
        verify(Ui.control(Probe, app, "appBar.tab.experiment").checked,
               "WISH opens the actual Experiment page");
        const experiment = Ui.page(app);
        const failures = [];
        for (const [bank, name] of names.entries()) {
            project.currentBank = bank;
            tryVerify(() => !project.calculating && project.currentExperiment.name === name &&
                      Probe.datasetReady(project), 15000, "The selected WISH bank publishes its observations: " + name);
            const chart = pattern(experiment);
            const styleControl = findChild(chart, "chart.toolbar.measuredStyle");
            verify(styleControl !== null, "The powder Pattern exposes its measured-style selector");
            compare(Array.from(styleControl.tokens), styles, "The range check exercises every powder measured style");
            const axis = findChild(chart, "chart.axis.y");
            const {low, high, uncertaintyLow} = measuredExtrema(blocks.get(name));
            const span = high - low;
            const padding = span / 10;
            const expected = [low - padding, high + padding];
            const tolerance = span * 1e-6;
            if (name === "wish_1_10")
                verify(uncertaintyLow < expected[0],
                       "The low-angle WISH bank has an uncertainty that extends beyond the required lower bound");
            for (const [index, style] of styles.entries()) {
                Preferences.patternMeasuredStyle = style;
                tryCompare(styleControl, "shownIndex", index, 2500,
                           "The selected bank is displaying its real measured style: " + style);
                chart.hideAllButMeasured();
                verify(waitForPolish(chart) && waitForRendering(chart),
                       "The measured-only view renders before reading its fitted axis");
                const actual = [axis.min, axis.max];
                if (!actual.every((value, endpoint) => Math.abs(value - expected[endpoint]) <= tolerance))
                    failures.push([style, name, actual, expected]);
            }
        }
        compare(failures, [], "All five WISH banks pad the same raw intensities by a tenth at each end in every powder style");
    }

    function test_single_crystal_bars_start_at_zero() {
        Preferences.singleCrystalMeasuredStyle = "bars";
        const project = open(Probe.repoUrl(path(heidi)));
        tryVerify(() => !project.calculating && Probe.datasetReady(project), 15000,
                  "The single-crystal reflections are ready for their bars");
        const chart = pattern();
        const bars = findChild(chart, "chart.toolbar.thinBars");
        tryCompare(bars, "visible", true, 2500, "The single-crystal plot really presents its Bars style");
        const axis = findChild(chart, "chart.axis.y");
        verify(axis.max > 0, "The single-crystal bar pane has nonzero intensity");
        compare(axis.min, 0, "The single-crystal bars stand on the zero baseline");
    }
}
