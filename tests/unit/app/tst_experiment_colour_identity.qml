// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "ApprovedPalette.js" as Approved
import QtQuick.Window
import QtQuick.Controls
import QtTest
import "ExampleProjects.js" as Examples
import "../../fixtures/scan_views/oklab.js" as Oklab
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

Item {
    id: surface
    width: 1400
    height: 1000
    Component {
        id: application
        Main {}
    }
    TestCase {
        id: test
        name: "ExperimentColourIdentity"
        when: windowShown
        property int oldTheme
        property var reference: JSON.parse(SettingsProof.repoText("tests/fixtures/single_crystal_pattern/powder-colours.json"))
        property var oldScheme
        function initTestCase() {
            oldTheme = Style.Colors.theme;
            try {
                oldScheme = Approved.getScheme(Preferences);
            } catch (error) {
                oldScheme = null;
            }
            surface.Window.window.width = surface.width;
            surface.Window.window.height = surface.height;
        }
        function cleanup() {
            Session.closeProject();
            Style.Colors.theme = oldTheme;
            if (oldScheme)
                Approved.setScheme(Preferences, oldScheme);
            else
                Preferences.resetToDefaults();
        }
        function icon(root) {
            return Render.descendants(root).find(item => item.isIcon === true && item.modelData.icon === ParameterNames.blockIcon("experiment"));
        }
        function ink(value) {
            return String(value).toLowerCase();
        }
        function test_one_experiment_colour_across_pages_data() {
            const subjects = [
                {
                    kind: "single",
                    example: "pd-neut-cwl_lbco-hrpt",
                    count: 1
                },
                {
                    kind: "joint",
                    source: Qt.resolvedUrl("../../fixtures/fit_tables/five"),
                    count: 5
                },
                {
                    kind: "scan",
                    example: "pd-neut-cwl_cosio-d20_scan-162f",
                    fixture: true,
                    count: 162
                }
            ];
            const rows = [];
            for (const subject of subjects)
                for (const scheme of reference.tokens)
                    for (const dark of [false, true])
                        rows.push(Object.assign({}, subject, {
                            tag: subject.kind + ("-" + scheme) + (dark ? "-dark" : "-light"),
                            scheme: scheme,
                            dark: dark
                        }));
            return rows;
        }
        function test_one_experiment_colour_across_pages(data) {
            Approved.setScheme(Preferences, data.scheme);
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            const opened = data.source ? Session.openProject(SettingsProof.copyProject(data.source)) : Examples.open(this, Session, data.example, data.fixture === true);
            verify(opened, "The colour witness opens the single dataset, the disjoint joint fit, or the 162-file scan");
            if (!data.source && !data.fixture)
                Examples.waitForOpen(this, Session, data.example);
            tryCompare(Session.project, "calculating", false, 15000, "The opened colour witness settles its initial calculation");
            compare(Session.project.experiments.count, data.count, "Each colour witness reaches its independently declared experiment or dataset count");
            const app = createTemporaryObject(application, null, {
                width: surface.width,
                height: surface.height,
                visible: true
            });
            tryVerify(() => app && app.pagesBuilt > 0 && app.pagesBuilt === app.pagesWanted, 5000,
                "The production window prepares the workflow pages");
            Ui.click(test, Probe, app, "appBar.tab.project");
            const project = Ui.page(app);
            verify(project && waitForPolish(project), "The actual Project description renders its experiment list");
            const list = findChild(project, "project.experiments");
            verify(list !== null, "The colour reference reaches the rendered Project experiment list");
            const scan = data.kind === "scan";
            const positions = data.count > 11 ? [0, 4, data.count - 5, data.count - 1] : Array.from({
                length: data.count
            }, (_, i) => i);
            const palette = reference.palettes[reference.tokens.indexOf(data.scheme)][data.dark ? "dark" : "light"];
            const curveInk = position => ink(scan
                ? Oklab.gradient(palette[0], palette[1], position / (data.count - 1))
                : palette[position < 2 ? position : position + 3]);
            const groupCount = scan ? 1 : data.count;
            compare(Render.descendants(list).filter(item => /^project\.experiments\.\d+$/.test(item.objectName)).length, groupCount,
                "Project lists one row per setup, including one for the entire scan");
            for (let position = 0; position < groupCount; ++position) {
                const row = findChild(list, "project.experiments." + position);
                verify(row !== undefined && icon(row) !== undefined, "The Project list materializes the requested experiment place " + position);
                compare(ink(icon(row).color), scan ? ink(Style.Colors.themeForegroundDisabled) : curveInk(position),
                    "The rendered experiment icon uses its approved palette position or the shared scan icon colour");
            }
            const failures = [];
            for (const consumer of ["Experiment", "Analysis", "Evolution"]) {
                if (consumer === "Evolution" && data.kind !== "scan")
                    continue;
                const pageName = consumer === "Experiment" ? "experiment" : "analysis";
                Ui.click(test, Probe, app, "appBar.tab." + pageName);
                let page;
                tryVerify(() => {
                    page = Render.descendants(app.contentItem).find(item => item.pageName === pageName && item.current);
                    return page !== undefined && page.pageViewItem !== null;
                }, 3000, "The real " + consumer + " page lays out its selector and chart");
                Ui.click(test, Probe, app, "mainArea.tab." + (consumer === "Evolution" ? "evolution" : "pattern"));
                const selectorName = scan ? "mainArea.datasets" : "mainArea.blocks";
                let selector;
                tryVerify(() => {
                    selector = Ui.find(page.pageViewItem, selectorName, true);
                    return selector !== null && selector.count === data.count;
                }, 3000, "The active selector contains the full experiment or dataset inventory on " + consumer);
                const roles = {};
                for (const position of positions) {
                    Session.project.currentExperimentIndex = position;
                    tryCompare(Session.project, "calculating", false, 15000, "The selected dataset calculation settles before its measured colour is read");
                    tryCompare(selector, "currentIndex", position, 2000, "The actual page selector follows the selected experiment identity");
                    verify(waitForPolish(page), "The selected experiment finishes page layout before colour inspection");
                    const selectedLine = Ui.find(selector, selectorName + ".line", true);
                    verify(selectedLine && icon(selectedLine), "The selected experiment has an actual rendered selector icon");
                    const selectorInk = scan ? ink(Style.Colors.blue) : curveInk(position);
                    tryVerify(() => ink(icon(selectedLine).color) === selectorInk, 2500,
                        "The closed selector redraws the approved icon colour for the selected row on " + consumer);
                    selector.popup.open();
                    const popupList = selector.popup.contentItem;
                    popupList.positionViewAtIndex(position, ListView.Contain);
                    popupList.forceLayout();
                    tryVerify(() => popupList.itemAtIndex(position) !== null, 2000, "The popup materializes the same dataset place as the Project list");
                    const popupIcon = icon(popupList.itemAtIndex(position));
                    verify(popupIcon !== undefined, "The actual popup delegate draws its experiment icon");
                    if (ink(popupIcon.color) !== selectorInk)
                        failures.push(consumer + " popup[" + position + "]=" + ink(popupIcon.color) + " expected=" + selectorInk);
                    selector.popup.close();
                    if (consumer !== "Evolution") {
                        let chart;
                        tryVerify(() => {
                            chart = Render.descendants(page.pageViewItem).find(item => item.objectName === "chart" && item.shown && item.visible);
                            return chart !== undefined && chart.experiment === Session.project.currentExperiment;
                        }, 2500, "The visible chart publishes the selected experiment on " + consumer);
                        const series = findChild(chart, "chart.series.meas");
                        const points = findChild(chart, "chart.measured");
                        verify(series !== null && points !== null, "The colour gate reaches both actual measured line and point consumers");
                        const expected = curveInk(position);
                        tryVerify(() => ink(series.color) === expected && ink(points.color) === expected, 2500,
                            "The measured line and points redraw with the approved colour on " + consumer);
                        for (const role of ["calc", "bkg", "resid", "bragg.0"]) {
                            const drawn = findChild(chart, "chart.series." + role);
                            verify(drawn !== null, "The calculated, background, residual and Bragg colour consumers remain present");
                            if (roles[role] === undefined)
                                roles[role] = ink(drawn.color);
                            compare(ink(drawn.color), roles[role], "Changing the experiment's palette place never changes its " + role + " role colour");
                        }
                    }
                }
            }
            compare(failures.length, 0, "The selectors and measured curves retain their approved colours across pages; actual mismatches: " + failures.join("; "));
        }
    }
}
