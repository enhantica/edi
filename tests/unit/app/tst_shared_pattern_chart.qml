// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQuick.Window
import QtTest
import "ExampleProjects.js" as Examples
import "MeasuredLoad.js" as MeasuredLoad
import edi.app
import EdiAcceptance 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import ReportAcceptance 1.0

Item {
    id: surface
    width: 1500
    height: 1000
    Component {
        id: appFactory
        Main {
            width: 1500
            height: 1000
            visible: true
        }
    }
    Component {
        id: spyFactory
        SignalSpy {
            signalName: "pointsReplaced"
        }
    }
    TestCase {
        id: test
        name: "SharedPatternChart"
        when: windowShown
        property var app
        property var savedMeasuredStyle
        function init() {
            savedMeasuredStyle = typeof Preferences.patternMeasuredStyle === "string" ? Preferences.patternMeasuredStyle : null;
            if (savedMeasuredStyle !== null)
                Preferences.patternMeasuredStyle = "linePoints";
            AppState.reset();
            app = appFactory.createObject(null);
            verify(app !== null && app.visible, "The chart gate opens the actual application window");
            app.requestActivate();
            tryCompare(app, "active", true, 2000, "Actual input reaches the active application window");
        }
        function cleanup() {
            if (savedMeasuredStyle !== null)
                Preferences.patternMeasuredStyle = savedMeasuredStyle;
            if (app) {
                app.close();
                app.destroy();
            }
            app = null;
            Session.closeProject();
        }
        function openExample() {
            verify(Examples.fixture(Session, "pd-neut-tof_ferrite-austenite-beer_joint"), "The shared-view vehicle is the committed two-bank BEER project");
            tryCompare(Session.project, "calculating", false, 10000, "The actual project calculation completes before chart interaction");
            compare(Session.project.experimentGroups.count, 1, "The two banks share one BEER experiment");
            compare(Session.project.datasets.count, 1, "The two bank curves belong to one measured dataset");
            compare(Array.from(Session.project.bankLabels), ["expt_n2", "expt_s2"], "The selector witness has both authored banks");
        }
        function page(name) {
            return Render.descendants(app.contentItem).find(item => item.pageName === name);
        }
        function showPage(name, pattern = true) {
            Ui.click(test, Probe, app, "appBar.tab." + name);
            tryVerify(() => page(name) && page(name).current, 2000, "Navigation reaches the actual " + name + " page");
            const current = page(name);
            tryVerify(() => !Ui.moving(app.contentItem), 2000, "Page navigation finishes moving before chart input");
            verify(waitForPolish(app), "The application completes layout before observing its chart");
            if (pattern) {
                const view = current.pageViewItem;
                verify(view && view.shown, "The current workflow page exposes its active MainView");
                const tab = Array.from(view.tabs).find(item => item.objectName === "mainArea.tab.pattern");
                verify(tab !== undefined && tab.visible && tab.enabled, "Each page offers an enabled Pattern tab while an experiment exists");
                if (!tab.checked)
                    click(tab);
                tryCompare(tab, "checked", true, 1000, "Real input selects the Pattern main-area tab");
                tryCompare(view, "displayedKey", "pattern", 2000, "The active MainView displays the selected Pattern pane");
                compare(current.mainTabIndex, view.tabIndex, "WorkflowPage reports the selected index from its active MainView");
                tryVerify(() => !Ui.moving(app.contentItem), 2000, "The Pattern pane finishes moving before chart input");
                app.update();
                verify(waitForRendering(app.contentItem), "The selected Pattern tab completes an explicitly requested application frame");
            }
            return current;
        }
        function charts(root) {
            return Render.descendants(root).filter(item => item.objectName === "chart" && item.report === null && item.experiment !== undefined);
        }
        function shownChart(name) {
            const current = showPage(name);
            let found;
            tryVerify(() => {
                found = charts(current).filter(item => item.visible && item.shown);
                return found.length === 1;
            }, 2000, "The shown page holds exactly one visible live pattern chart");
            return found[0];
        }
        function named(root, name) {
            const found = findChild(root, name);
            verify(found !== null, "The actual chart retains its observable " + name + " control or series");
            return found;
        }
        function click(item) {
            tryVerify(() => !Ui.moving(app.contentItem), 2000, "Viewports finish moving before the next real input");
            verify(waitForPolish(app), "Real input follows completed application layout");
            app.update();
            verify(waitForRendering(app.contentItem), "The settled input target has a rendered frame");
            tryVerify(() => item.enabled && Ui.clickPoint(item) !== null, 2000, "Real input targets the exposed portion of an enabled control: " + item.objectName);
            const point = Ui.clickPoint(item);
            mouseClick(item, point.x, point.y);
            app.update();
            verify(waitForRendering(app.contentItem), "Real pointer input is followed by a rendered frame");
        }
        function toolbarInput(control) {
            const row = control.parent;
            if (row.objectName !== "chart.toolbar" || !row.overflow.includes(control))
                return {control, popup: null};
            verify(!Ui.exposed(control), "The overflow control is outside the visible chart toolbar");
            click(named(row, "chart.toolbar.more"));
            const popup = named(row, "chart.toolbar.more.popup");
            tryCompare(popup, "opened", true, 1000, "Real input opens the active chart toolbar's More menu");
            let copy;
            tryVerify(() => {
                copy = Ui.find(popup.contentItem, control.objectName + ".overflow");
                return copy !== null && copy.enabled && Ui.exposed(copy);
            }, 1000, "More exposes the corresponding enabled chart control: " + control.objectName);
            return {control: copy, popup};
        }
        function closeToolbarMenu(input) {
            if (input.popup && input.popup.opened) {
                verify(SettingsProof.key(input.control, Qt.Key_Escape), "Escape reaches the active chart toolbar menu");
                tryCompare(input.popup, "opened", false, 1000, "The chart toolbar menu closes before the next input");
            }
        }
        function clickToolbar(control) {
            const input = toolbarInput(control);
            compare(input.control.checked, control.checked, "The exposed chart toggle reflects the original control's checked state");
            click(input.control);
            closeToolbarMenu(input);
        }
        function select(combo, index) {
            verify(combo.count > index, "The actual selector contains the non-default witness option");
            const input = toolbarInput(combo);
            const selector = input.control;
            compare(selector.currentIndex, combo.currentIndex, "The exposed selector reflects the original control's current choice");
            selector.forceActiveFocus();
            click(selector);
            verify(SettingsProof.key(selector, Qt.Key_Home), "Home reaches the real selector window");
            for (let row = 0; row < index; ++row)
                verify(SettingsProof.key(selector, Qt.Key_Down), "Down reaches the real selector window");
            verify(SettingsProof.key(selector, Qt.Key_Return), "Return reaches the real selector window");
            tryCompare(combo, "currentIndex", index, 1000, "Keyboard input changes the original selector");
            closeToolbarMenu(input);
        }
        function toolbarToggles(chart) {
            const actions = ["chart.toolbar.more", "chart.toolbar.reset"];
            return Render.descendants(chart).filter(item => item.visible && typeof item.checked === "boolean" && item.objectName.startsWith("chart.toolbar.") && !actions.includes(item.objectName) && !item.objectName.endsWith(".overflow"));
        }
        function viewState(chart) {
            const x = named(chart, "chart.axis.x");
            const y = named(chart, "chart.axis.y");
            const toggles = toolbarToggles(chart).map(item => [item.objectName, item.checked]);
            toggles.sort((left, right) => left[0].localeCompare(right[0]));
            return {
                experiment: chart.experiment,
                xAxis: named(chart, "chart.toolbar.xaxis").currentIndex,
                yScale: named(chart, "chart.toolbar.yscale").currentIndex,
                xMin: x.min,
                xMax: x.max,
                yMin: y.min,
                yMax: y.max,
                toggles: JSON.stringify(toggles)
            };
        }
        function sameState(chart, expected) {
            const actual = viewState(chart);
            verify(actual.experiment === expected.experiment, "The chart retains the selected experiment across pages");
            compare(actual.xAxis, expected.xAxis, "The x-axis choice is shared by every page");
            compare(actual.yScale, expected.yScale, "The y-scale choice is shared by every page");
            compare(actual.toggles, expected.toggles, "Every visible toolbar toggle retains its state across pages");
            for (const key of ["xMin", "xMax", "yMin", "yMax"])
                verify(Math.abs(actual[key] - expected[key]) <= Math.max(1, Math.abs(expected[key])) * 1e-9, "The zoomed and panned " + key + " stays unchanged after navigation");
        }
        function test_actual_chart_observers_and_input() {
            openExample();
            const chart = shownChart("experiment");
            const legend = named(chart, "chart.toolbar.legend");
            const original = legend.checked;
            clickToolbar(legend);
            tryCompare(legend, "checked", !original, 1000, "The real-window input control changes the actual legend toggle");
            clickToolbar(legend);
            tryCompare(legend, "checked", original, 1000, "The real-window input control restores the actual legend toggle");
            const scale = named(chart, "chart.toolbar.yscale");
            const next = (scale.currentIndex + 1) % scale.count;
            const measured = named(chart, "chart.measured");
            const line = named(chart, "chart.series.calc");
            verify(measured.count > 0 && line.count > 0, "The drawing observer control sees real measured and calculated data");
            const spy = spyFactory.createObject(surface, {
                target: line
            });
            verify(spy.valid, "The observer control connects to the actual Qt-series replacement signal");
            const revision = measured.revision;
            select(scale, next);
            tryVerify(() => measured.revision > revision && spy.count > 0, 1500, "Visible actual input reaches both measured and Qt-series drawing observers");
            verify(charts(app.contentItem).includes(chart), "The whole-window census includes its actual visible chart");
            spy.destroy();
        }
        function test_structure_pattern_requires_experiment() {
            openExample();
            MeasuredLoad.removeExperiments(test, app, Session.project);
            compare(Session.project.experiments.count, 0, "The disabled-tab witness really has no experiment");
            const current = showPage("structure", false);
            const view = current.pageViewItem;
            verify(view && view.shown, "The Structure page exposes its active MainView");
            const tabs = Array.from(view.tabs).filter(tab => tab.visible);
            compare(tabs.map(tab => tab.text), ["Structure", "Pattern"], "Structure and Pattern are the ordered visible Structure tabs");
            compare(tabs.map(tab => tab.enabled), [true, false], "Only Structure is enabled without an experiment");
            const routedTabs = Array.from(current.mainTabs);
            compare(routedTabs.length, view.tabs.length, "WorkflowPage exposes the complete active view tab model");
            verify(routedTabs.every((tab, index) => tab === view.tabs[index]), "WorkflowPage routes each tab to the matching active view button");
            compare(tabs[1].enabled, false, "The Pattern tab is disabled without an experiment");
            verify(Session.project.createExperiment(), "Adding a real experiment changes the disabled-tab precondition");
            tryCompare(tabs[1], "enabled", true, 1000, "The same Pattern tab enables when an experiment is created");
            Session.project.removeExperiment(0);
            tryCompare(tabs[1], "enabled", false, 1000, "Removing the last experiment disables Pattern again");
            verify(current.pageViewItem === view, "Experiment changes preserve the Structure page's MainView identity");
        }
        function test_all_hosts_follow_one_shared_view() {
            openExample();
            const original = shownChart("experiment");
            const retained = {experiment: page("experiment").pageViewItem};
            for (const name of ["analysis", "structure", "experiment", "analysis", "structure"]) {
                const shown = shownChart(name);
                const view = page(name).pageViewItem;
                if (retained[name] === undefined)
                    retained[name] = view;
                verify(view === retained[name], "Returning to a page preserves its active MainView identity: " + name);
                verify(shown.experiment === Session.project.currentExperiment, "Every retained host shows the selected shared experiment");
                const all = charts(app.contentItem);
                verify(all.includes(original) && all.includes(shown), "The census includes the original and current chart without requiring reparenting");
                compare(all.filter(item => item.visible && item.shown).length, 1, "Only the current Pattern host is eligible to draw");
                for (const hidden of all.filter(item => item !== shown))
                    verify(!hidden.visible || !hidden.shown, "Every retained fallback chart is hidden or paused");
            }
        }
        function test_view_change_follows_every_page_data() {
            return [
                {
                    tag: "experiment",
                    origin: "experiment"
                },
                {
                    tag: "analysis",
                    origin: "analysis"
                },
                {
                    tag: "structure",
                    origin: "structure"
                }
            ];
        }
        function test_view_change_follows_every_page(data) {
            openExample();
            const chart = shownChart(data.origin);
            const before = viewState(chart);
            clickToolbar(named(chart, "chart.toolbar.legend"));
            clickToolbar(named(chart, "chart.toolbar.hover"));
            clickToolbar(named(chart, "chart.toolbar.pan"));
            select(named(chart, "chart.toolbar.yscale"), before.yScale === 0 ? 1 : 0);
            select(named(chart, "chart.toolbar.xaxis"), before.xAxis === 0 ? 1 : 0);
            let actualSelector;
            tryVerify(() => {
                actualSelector = Ui.find(page(data.origin), "mainArea.series.bank.box", true);
                return actualSelector !== null && actualSelector.enabled;
            }, 2000, "Every Pattern page offers the real bank selector for the BEER measurement");
            select(actualSelector, actualSelector.currentIndex === 0 ? 1 : 0);
            tryVerify(() => chart.experiment === Session.project.currentExperiment, 1000, "The chart follows the new bank selected through its real control");
            const pointer = named(chart, "chart.pointer");
            verify(pointer.width > 100 && pointer.height > 50, "The zoom witness has a real nonempty chart plot");
            clickToolbar(named(chart, "chart.toolbar.zoom"));
            const wide = viewState(chart);
            mouseDrag(pointer, pointer.width * 0.2, pointer.height * 0.2, pointer.width * 0.5, pointer.height * 0.5);
            wait(350);
            const zoomed = viewState(chart);
            verify(zoomed.xMax - zoomed.xMin < wide.xMax - wide.xMin, "Box input actually narrows the x range before navigation");
            clickToolbar(named(chart, "chart.toolbar.pan"));
            mouseDrag(pointer, pointer.width * 0.5, pointer.height * 0.5, pointer.width * 0.1, 0);
            wait(350);
            const expected = viewState(chart);
            verify(expected.xMin !== zoomed.xMin, "Pan input actually moves the zoomed range before navigation");
            verify(expected.toggles !== before.toggles && expected.xAxis !== before.xAxis && expected.yScale !== before.yScale && expected.experiment !== before.experiment, "The witness changes real toggles, both axes and the selected experiment instead of comparing defaults");
            for (const destination of ["experiment", "analysis", "structure", data.origin])
                sameState(shownChart(destination), expected);
        }
        function toolbarNames() {
            return ["legend", "hover", "structureCurves", "includedRange", "subtractBackground", "pan", "zoom"];
        }
        function test_toolbar_toggles_follow_every_page_data() {
            const rows = [];
            for (const row of test_view_change_follows_every_page_data())
                for (const button of toolbarNames())
                    rows.push({
                        tag: row.origin + "-" + button,
                        origin: row.origin,
                        button
                    });
            return rows;
        }
        function test_toolbar_toggles_follow_every_page(data) {
            openExample();
            const chart = shownChart(data.origin);
            const buttons = toolbarToggles(chart);
            verify(buttons.length >= 4, "The toggle witness includes the real legend, tooltip and pointer-mode controls");
            compare(buttons.map(button => button.objectName).sort().join(), toolbarNames().map(name => "chart.toolbar." + name).sort().join(), "Separate toolbar actors cover every chart setting toggle exactly, including overflow");
            const target = named(chart, "chart.toolbar." + data.button);
            if (["pan", "zoom"].includes(data.button) && target.checked) {
                clickToolbar(named(chart, "chart.toolbar." + (data.button === "pan" ? "zoom" : "pan")));
                tryCompare(target, "checked", false, 1000, "The exclusive pointer control starts from a changed-state witness");
            }
            for (const button of buttons.filter(item => item === target)) {
                const old = button.checked;
                clickToolbar(button);
                tryCompare(button, "checked", !old, 1000, "The actual toolbar toggle changes before its cross-page comparison: " + button.objectName);
                const expected = viewState(chart);
                for (const destination of ["experiment", "analysis", "structure", data.origin])
                    sameState(shownChart(destination), expected);
            }
        }
        function test_hidden_pages_do_no_chart_work() {
            openExample();
            for (const name of ["experiment", "analysis", "structure"])
                shownChart(name);
            const current = shownChart("experiment");
            const measured = named(current, "chart.measured");
            const signal = spyFactory.createObject(surface, {
                target: named(current, "chart.series.calc")
            });
            verify(signal.valid && measured.count > 0, "The positive observer reaches real measured data and Qt-series signals");
            const initial = measured.revision;
            const scale = named(current, "chart.toolbar.yscale");
            const next = scale.currentIndex === 1 ? 0 : 1;
            console.log("DRAWING_UPLOAD_Y_SCALE " + scale.currentIndex + " -> " + next);
            select(scale, next);
            tryVerify(() => measured.revision > initial && signal.count > 0, 1500, "Visible input reaches both independent drawing upload observers");
            signal.destroy();
            showPage("project", false);
            const all = charts(app.contentItem);
            verify(all.length > 0, "The hidden-work census retains every initialized chart, including fallback hosts");
            const observations = all.map(chart => {
                const layer = named(chart, "chart.measured");
                const spy = spyFactory.createObject(surface, {
                    target: named(chart, "chart.series.calc")
                });
                verify(spy.valid, "Every retained chart has a connected actual Qt upload observer");
                return {
                    chart,
                    layer,
                    spy,
                    pending: true
                };
            });
            wait(350);
            for (const row of observations) {
                verify(!row.chart.visible || !row.chart.shown, "Every retained chart is paused with no visible Pattern host");
                row.spy.clear();
                row.revision = row.layer.revision;
            }
            // Multiple pending changes must coalesce into one catch-up per shown host.
            for (let index = 0; index < 3; ++index) {
                Session.project.currentExperimentIndex = Session.project.currentExperimentIndex === 0 ? 1 : 0;
                tryCompare(Session.project, "calculating", false, 10000, "Each real hidden dataset change finishes calculation");
                app.width += 11;
            }
            wait(350);
            for (const row of observations) {
                compare(row.layer.revision, row.revision, "Every hidden retained chart performs zero measured uploads after data and geometry invalidation");
                compare(row.spy.count, 0, "Every hidden retained chart performs zero Qt-series uploads");
            }
            for (const name of ["experiment", "analysis", "structure"]) {
                const restored = shownChart(name);
                const row = observations.find(value => value.chart === restored);
                verify(row !== undefined, "The shown host belongs to the complete preexisting hidden-chart census");
                if (row.pending)
                    tryVerify(() => row.layer.revision > row.revision && row.spy.count > 0, 1500, "Showing each retained host consumes its deferred update");
                wait(350);
                if (row.pending) {
                    compare(row.layer.revision - row.revision, 1, "Each shown host coalesces pending changes into one measured catch-up");
                    compare(row.spy.count, 1, "Each shown host coalesces pending changes into one Qt-series catch-up");
                } else {
                    verify(row.layer.revision - row.revision <= 1 && row.spy.count <= 1, "Moving an already caught-up single chart does no duplicate update work");
                }
                row.pending = false;
                verify(restored.experiment === Session.project.currentExperiment, "Each shown host catches up to the newest experiment");
                row.revision = row.layer.revision;
                row.spy.clear();
            }
            for (const row of observations)
                row.spy.destroy();
        }
    }
}
