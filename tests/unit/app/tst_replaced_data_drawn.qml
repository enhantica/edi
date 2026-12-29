// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EdiFitReference 1.0
import EdiChartReference 1.0
import ChartBackendAcceptance 1.0
import TooltipAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render
import "MeasuredLoad.js" as MeasuredLoad

TestCase {
    id: test
    name: "ReplacedData"
    when: windowShown
    property var app
    Component {
        id: application
        Main {}
    }
    function init() {
        RunLog.dismissCrash();
        AppState.reset();
        app = application.createObject(null, {
            width: 1280,
            height: 900,
            visible: true
        });
        verify(app !== null, "Replacement opens a real application window");
        app.requestActivate();
        app.update();
        verify(waitForRendering(app.contentItem), "Replacement observes the application's rendered window");
    }
    function cleanup() {
        Session.closeProject();
        if (app)
            app.destroy();
        app = null;
    }
    function press(item, inputDelay = 0) {
        app.update();
        verify(waitForRendering(app.contentItem), "Actual input follows a rendered frame");
        const point = Ui.clickPoint(item);
        verify(point && item.enabled, "The real action is exposed and enabled");
        mouseClick(item, point.x, point.y, undefined, undefined, inputDelay);
    }
    function open(kind) {
        verify(Session.openProject(SettingsProof.copyProject(Probe.referenceUrl(kind))), "The regression opens its independently authored " + kind + " input");
        tryCompare(Session.project, "calculating", false, 15000, "Initial diffraction calculation settles before loading the new row");
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        tryVerify(() => app.pagesBuilt === app.pagesWanted, 10000, "The actual experiment workflow finishes building before input");
    }
    function chartPage(page) {
        Ui.click(test, Probe, app, "appBar.tab." + page);
        const owner = Render.descendants(Ui.page(app)).find(item => item.pageName === page && item.current);
        verify(owner !== undefined, "The active loader exposes the real workflow page before chart selection");
        let tab;
        tryVerify(() => {
            tab = owner.pageViewItem ? Array.from(owner.pageViewItem.tabs).find(item => item.objectName === "mainArea.tab.pattern") : null;
            return tab && tab.enabled && Ui.rendered(tab);
        }, 5000, "The real " + page + " page offers its rendered Pattern tab before input");
        if (!tab.checked)
            press(tab);
        tryCompare(tab, "checked", true, 2000, "Pointer input selects the Pattern view");
        tryVerify(() => !Ui.moving(app.contentItem), 2000, "The chart viewport finishes moving before hover");
        app.update();
        verify(waitForRendering(app.contentItem), "The selected chart publishes a rendered frame");
        let chart;
        tryVerify(() => {
            chart = Render.descendants(owner.pageViewItem).find(item => item.objectName === "chart" && item.shown && Ui.rendered(item));
            return !!chart;
        }, 3000, "The active workflow owns its live shared chart");
        return chart;
    }
    function loadFirstMeasurements(kind, hoverTarget = null) {
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        let sidebar, main, point;
        tryVerify(() => {
            sidebar = findChild(Ui.page(app), "workflow.experiment.manualSidebar");
            main = sidebar && findChild(sidebar, "sideBar.tab.basic");
            point = Ui.clickPoint(main);
            return point !== null && main.enabled;
        }, 5000, "The active Experiment sidebar exposes its Main tab for input");
        mouseClick(main, point.x, point.y);
        tryCompare(main, "checked", true, 2000, "Pointer input selects the Experiment sidebar Main tab");
        let group;
        tryVerify(() => {
            group = Ui.find(sidebar, "group.experiments", true);
            return group !== null;
        }, 2000, "The selected Main sidebar exposes its actual Experiments group");
        Ui.scrollIntoView(group.titleArea);
        if (group.collapsed)
            press(group.titleArea);
        tryVerify(() => !group.collapsed && !group.folding, 2000, "The actual Experiments table finishes expanding before its row menu is used");
        const project = Session.project;
        project.askDataLoadOptions = true;
        verify(project.createExperiment(), "Initial measurements use a new experiment");
        const index = project.currentExperimentIndex;
        if (kind === "single")
            verify(project.setExperimentType(index, "sampleForm", "single crystal"),
                   "The new row declares its single-crystal form before loading");
        project.currentExperiment.instrument.parameterNamed("setup_wavelength").value = 1.54;
        let load;
        tryVerify(() => {
            const table = findChild(group, "experiments.list");
            load = Ui.find(group, "experiments.loadData." + project.currentExperimentGroup, true);
            return table && table.count > project.currentExperimentGroup && table.roomColumn && table.roomColumn.height > 0 &&
                   load && load.enabled;
        }, 3000, "The laid-out Experiments table exposes the new row's first-load action");
        Ui.scrollIntoView(load);
        verify(waitForPolish(app.contentItem), "The data cell finishes layout before clicking Load");
        // A press on the cell beside the Load button selects the row.
        const button = Render.descendants(load).find(item =>
            item !== load && item.text === load.text && typeof item.clicked === "function");
        verify(button && button.enabled && Ui.exposed(button), "The fresh row exposes its enabled Load button");
        let inputDelay = 0;
        for (let parent = button.parent; parent; parent = parent.parent)
            if (typeof parent.pressDelay === "number")
                inputDelay = Math.max(inputDelay, parent.pressDelay + 1);
        press(button, inputDelay);
        // The common local-files source opens the chooser, where the format families now live.
        let action;
        tryVerify(() => {
            action = Probe.objectsWithProperty(app, "objectName").find(item =>
                item.objectName === "experiments.load.dataFiles" && item.enabled && Ui.exposed(item));
            return !!action;
        }, 2000, "The fresh row opens its enabled local-files action");
        press(action);
        let dialogs;
        tryVerify(() => {
            dialogs = Array.from(SettingsProof.projectFileDialogs(app, false));
            return dialogs.length === 1;
        }, 2000, "The local-files action opens exactly one real system chooser");
        const family = kind === "single" ? "Reflections" : "Text columns";
        const chooser = dialogs[0];
        const filter = Array.from(chooser.nameFilters).findIndex(name => name.startsWith(family + " ("));
        verify(filter >= 0, "The chooser offers the " + family + " file family for " + kind + " data");
        chooser.selectedNameFilter.index = filter;
        compare(chooser.selectedNameFilter.index, filter, "The chosen file-family filter is active");
        const file = Probe.referenceUrl(kind === "powder" ? "replacement.xye" : "replacement.dat");
        MeasuredLoad.run(this, app, Session.project, () => {
            verify(SettingsProof.chooseProjectLocation(chooser, file, false), "The real chooser delivers the independently authored measurement file");
            if (hoverTarget)
                verify(TooltipClock.movePointer(hoverTarget, hoverTarget.width * 0.6, hoverTarget.height * 0.6), "A real hover reaches the previous drawing immediately after the chooser accepts the first load, before settling");
        });
        tryVerify(() => {
            const current = Session.project.currentExperiment;
            const measured = kind === "powder" ? current.measCalcPoints().meas : Probe.rows(current.singleCrystalReflections).map(row => row.intensityMeas);
            return measured && measured.length === (kind === "powder" ? 6 : 3) && measured[0] === 23;
        }, 10000, "The first load really publishes the independently authored new observations");
        tryVerify(() => !Session.project.calculating, 15000, "Loading the first measurements finishes the actual recalculation");
    }
    function fit() {
        const f = Session.project.fit;
        verify(f.available, "The authored powder input permits an actual fit before another row loads its observations");
        f.start();
        tryVerify(() => !f.running && f.outcome !== "", 15000, "An actual completed fit establishes old quality and status values");
        verify(f.goodnessOfFit !== "", "The regression starts with a real prior chi-square");
        for (const dialog of Probe.objectsWithProperty(app, "opened").filter(item => item.opened && typeof item.standardButton === "function")) {
            const ok = dialog.standardButton(Dialog.Ok);
            if (ok)
                press(ok);
        }
    }
    function test_a_hover_all_chart_panes_data() {
        return [
            {
                tag: "powder"
            },
            {
                tag: "single"
            }
        ];
    }
    function test_a_hover_all_chart_panes(data) {
        open(data.tag);
        const oldChart = chartPage("experiment");
        if (Qt.platform.os === "osx" && Qt.platform.pluginName === "offscreen")
            skip("Native Qt Graphs hover requires Cocoa with an active window session on macOS");
        verify(ChartBackendProof.gpu(oldChart), "Hover regression uses the real Qt Graphs RHI renderer, not the Qt Quick software fallback");
        const image = ChartBackendProof.snapshot(oldChart);
        verify(image.valid && image.ink > 0, "Populated chart series really draw before loading a new row");
        verify(TooltipClock.movePointer(oldChart, oldChart.width / 2, oldChart.height / 2), "A genuine window mouse move enters the old drawing before loading the new row");
        loadFirstMeasurements(data.tag, oldChart);
        const visited = [];
        for (const page of ["experiment", "analysis", "structure"]) {
            const chart = chartPage(page);
            const panes = Render.descendants(chart).filter(item => item.seriesList !== undefined && Ui.rendered(item));
            const names = panes.map(item => item.objectName);
            verify(names.includes("chart.view.main") && names.includes("chart.view.residual"), "The hover reaches both data and residual plots after first load");
            if (data.tag === "powder")
                verify(names.includes("chart.view.bragg"), "The new powder experiment also reaches its Bragg point renderer");
            for (const pane of panes) {
                for (const y of [0.1, 0.5, 0.9])
                    for (const x of [0.1, 0.3, 0.5, 0.7, 0.9])
                        verify(TooltipClock.movePointer(pane, pane.width * x, pane.height * y), "Every live chart pane receives actual native hover moves after first load");
                visited.push(page + ":" + pane.objectName);
            }
            app.update();
            verify(waitForRendering(app.contentItem), "The native scene remains alive and renders after every hover sweep");
            if (page !== "structure") {
                const owner = Render.descendants(Ui.page(app)).find(item => item.pageName === page && item.current);
                const comparison = Array.from(owner.pageViewItem.tabs).find(item => item.objectName === "mainArea.tab.measCalc");
                verify(comparison && comparison.enabled, "The new measurements enables its real measured-versus-calculated chart on each eligible host");
                press(comparison);
                tryCompare(comparison, "checked", true, 2000, "Actual pointer input selects the comparison chart after first load");
                tryVerify(() => !Ui.moving(app.contentItem), 2000, "The measured-versus-calculated viewport settles before hover");
                const currentView = owner.pageViewItem.items[owner.pageViewItem.tabIndex];
                verify(currentView && currentView.shown, "The comparison hover is scoped to the tab's actual current item");
                const plots = Render.descendants(currentView).filter(item => item.seriesList !== undefined && Ui.rendered(item));
                compare(plots.length, 1, "The real comparison tab exposes exactly its current Qt Graphs plot");
                for (const pane of plots) {
                    for (const y of [0.1, 0.5, 0.9])
                        for (const x of [0.1, 0.3, 0.5, 0.7, 0.9])
                            verify(TooltipClock.movePointer(pane, pane.width * x, pane.height * y), "The measured-versus-calculated point renderer receives genuine native hover moves after first load");
                    visited.push(page + ":comparison");
                }
                app.update();
                verify(waitForRendering(app.contentItem), "The comparison scene remains alive after first load and hover");
            }
        }
        verify(visited.length >= 8, "The hover gate cannot pass without reaching the real plots on every workflow host");
        console.info("REPLACED_DATA_HOVER " + JSON.stringify(visited));
    }
    function test_b_first_load_recalculates_on_the_measured_grid() {
        open("powder");
        loadFirstMeasurements("powder");
        const e = Session.project.currentExperiment;
        compare(e.pattern.count, 6, "The first load publishes all six authored observations");
        compare(e.pattern.xMin, 31, "The calculation takes the new observation grid's first abscissa");
        compare(e.pattern.xMax, 71, "The calculation takes the new observation grid's last abscissa");
        compare(Array.from(e.measCalcPoints().meas), [23, 29, 19, 31, 17, 37], "The live measured series equals the independently supplied observation rows");
        verify(!e.pattern.stale && e.pattern.calculationError === "", "The new pattern is current and reports no calculation failure");
        verify(FitOracle.freshCalculated(Session.project), "The displayed calculation after first load equals a fresh calculation of the new data state");
    }
    function needInputs() {
        verify(SettingsProof.fileFacts(Probe.referenceUrl("."), "powder/structures/phase.edi").exists,
               "The native runner stages the authored replacement inputs before exercising this route");
    }
    function experimentBeforeStructure() {
        verify(Session.startUntitledProject(), "The file-based workflow starts an untitled project");
        const project = Session.project;
        verify(project.createExperiment(), "The experiment is added before any structure");
        const experiment = project.currentExperiment;
        experiment.instrument.parameterNamed("setup_wavelength").value = 1.54;
        compare(experiment.linkedStructureId, "", "The new experiment starts without a linked structure");
        tryCompare(project, "calculating", false, 15000, "The original empty calculation settles");
        verify(project.loadStructure(Probe.referenceUrl("powder/structures/phase.edi")),
               "The ordinary structure reader adds the authored Ni phase");
        tryCompare(project, "calculating", false, 15000, "Loading the phase settles before the chart is inspected");
        return project;
    }
    function calculatedRange(chart) {
        const points = ChartOracle.points(ChartOracle.object(chart, "chart.series.calc"));
        const intensities = points.map(point => point.y).filter(Number.isFinite);
        return intensities.length > 1 ? Math.max(...intensities) - Math.min(...intensities) : 0;
    }
    function test_d_linking_first_structure_refreshes_the_visible_curve() {
        needInputs();
        const project = experimentBeforeStructure();
        const chart = chartPage("experiment");
        const links = project.currentExperiment.linkedStructures;
        if (links.count === 0) {
            compare(calculatedRange(chart), 0, "The unlinked experiment begins with no diffraction peaks");
            verify(links.canAppend, "The newly loaded structure is available in the link table");
            links.append();
        }
        compare(project.currentExperiment.linkedStructureId, "phase",
                "The experiment is linked to the new Ni phase");
        tryCompare(project, "calculating", false, 15000, "The link's calculation settles");
        tryVerify(() => calculatedRange(chart) > 0, 5000,
                  "Linking the first phase draws a varying calculated series without another edit");
    }
    function test_e_first_measured_file_rescales_the_visible_chart() {
        needInputs();
        const project = experimentBeforeStructure();
        const links = project.currentExperiment.linkedStructures;
        if (links.count > 0) {
            verify(links.setEnabled(0, false), "The range witness begins with the phase disabled");
            tryCompare(project, "calculating", false, 15000, "The old flat pattern settles");
        }
        const chart = chartPage("experiment");
        const axis = ChartOracle.object(chart, "chart.axis.y");
        verify(axis && axis.max < 41000, "The old flat pattern does not cover the new measurement range");

        project.askDataLoadOptions = true;
        MeasuredLoad.run(this, app, project, () =>
            verify(project.loadDataInto(project.currentExperiment, Probe.referenceUrl("wide-intensity.xye")),
                   "The ordinary loader takes the new experiment's first measured file"));
        tryCompare(project, "calculating", false, 15000, "Loading the measured file settles");
        compare(Array.from(project.currentExperiment.measCalcPoints().meas),
                [23000, 29000, 19000, 31000, 17000, 41000],
                "The experiment receives all the independently authored intensities");
        tryVerify(() => axis.min <= 17000 && axis.max >= 41000, 5000,
                  "First measured data fit the visible y-axis without a manual chart reset");
    }
    function test_c_replacement_retires_old_quality_and_status() {
        open("powder");
        fit();
        const project = Session.project;
        const old = project.currentExperiment;
        verify(old.fitOutcome !== "" && project.fit.goodnessOfFit !== "",
               "The prior fit establishes an outcome and quality");
        MeasuredLoad.run(this, app, project, () => {
            verify(!project.loadDataInto(old, Probe.referenceUrl("replacement.xye")),
                   "Replacing measured data waits for the user's answer (ADR-0149)");
            MeasuredLoad.answerOneWay(this, Ui.experimentDialog(this, app, "datasets.replaceData"), true);
        });
        tryVerify(() => !project.calculating && Probe.datasetReady(project), 15000,
                  "Replacement publishes the new measured grid before the chart checks");
        const current = project.currentExperiment;
        compare(Array.from(current.measCalcPoints().meas), [23, 29, 19, 31, 17, 37],
                "The fitted row now holds the independently authored replacement observations");
        compare(current.fitOutcome, "", "A fit to old observations supplies no outcome for new data");
        for (const page of ["experiment", "analysis", "structure"])
            compare(chartPage(page).reliability, "", "Replacement cannot display the old reliability");
        const status = findChild(app, "statusBar.fit");
        verify(status !== null, "The stale-quality check reaches the actual status bar");
        const chi = Render.descendants(status).filter(item => item.keyText === "χ²" && typeof item.valueText === "string" && Ui.exposed(item));
        verify(chi.every(item => item.valueText === ""), "The status bar clears the old chi-square");
        const outcome = findChild(app, "statusBar.fit.outcome");
        verify(!Ui.exposed(outcome) || outcome.valueText === "" || outcome.valueText === "Outdated",
               "The status bar retires the old fit outcome");
    }
}
