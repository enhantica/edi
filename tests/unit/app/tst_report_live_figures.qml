// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render

Rectangle {
    width: 1300
    height: 1000
    Component {
        id: pageFactory
        ReportPage {}
    }
    TestCase {
        id: test
        name: "ReportLiveFigures"
        when: windowShown
        property var page
        function init() {
            verify(SettingsProof.beginConsoleCapture(), "The console observer forwards the real QtTest handler while capturing warnings and critical messages");
        }
        function cleanup() {
            Session.closeProject();
            if (page) {
                verify(waitForPolish(page) && waitForRendering(page), "Closing the project settles its figures before the report page leaves the window");
                page.destroy();
            }
            page = null;
            wait(0);
            compare(SettingsProof.consoleMessages().length, 0, "Report figure construction, layout and teardown remain free of plot-width loops and missing-window critical messages");
        }
        function test_console_observer_qualifies_both_message_severities() {
            SettingsProof.qualifyConsoleCapture();
            const messages = SettingsProof.consoleMessages();
            compare(messages.length, 2, "The console observer reaches independently emitted warning and critical escape controls");
            verify(messages.some(row => row.severity === "warning" && row.text.includes("plotWidth")), "The console observer captures the actual binding-loop warning channel");
            verify(messages.some(row => row.severity === "critical" && row.category === "qt.graphs2d" && row.text.includes("window doesn't exist")), "The console observer captures the actual Qt Graphs critical channel");
            verify(SettingsProof.beginConsoleCapture(), "Synthetic console controls are cleared before observing real report teardown");
        }
        function open(path) {
            verify(Session.openProject(typeof path === "string" && !path.startsWith("file:") ? Probe.repoUrl(path) : path), "The live-report witness opens an independently committed project: " + Session.lastError);
            tryCompare(Session.project, "calculating", false, 15000, "The live-report witness finishes loading before showing figures");
            page = pageFactory.createObject(parent, {
                width: 1300,
                height: 1000,
                current: true
            });
            verify(page !== null && waitForPolish(page), "The actual Report page lays out its live figures");
            verify(waitForRendering(page), "The actual Report page completes a frame before observing its figure controllers");
        }
        function test_report_figures_have_no_chart_console_warnings_data() {
            return [
                {
                    tag: "fitted",
                    path: "tests/fixtures/report_options/pairs"
                },
                {
                    tag: "scan",
                    path: ExampleRoots.fixed("pd-neut-cwl_cosio-d20_scan-162f/project")
                },
                {
                    tag: "multibank",
                    path: ExampleRoots.fixed("pd-neut-tof_ncaf-wish-5bank_start-5/project")
                }
            ];
        }
        function test_report_figures_have_no_chart_console_warnings(data) {
            failOnWarning(/(?:Binding loop detected for property.*plotWidth|window doesn't exist)/);
            open(data.path);
            if (data.tag === "fitted")
                verify(Session.project.fit.available, "The fitted console witness actually holds a fit result");
            const preview = findChild(page, "report.preview");
            verify(preview !== null && preview.contentHeight > 0, "The console gate reaches a nonempty actual report preview");
            for (const position of [0, preview.contentHeight / 2, Math.max(0, preview.contentHeight - preview.height)]) {
                preview.contentY = position;
                verify(waitForPolish(preview) && waitForRendering(preview), "Scrolling flushes each actual report figure's layout and frame");
            }
            Session.closeProject();
            verify(waitForPolish(page) && waitForRendering(page), "Closing flushes figure teardown without a missing-window warning");
        }
        function test_report_says_why_no_correlations_are_drawn_data() {
            return [
                {
                    tag: "none-fitted",
                    text: "No correlations yet"
                },
                {
                    tag: "above-the-level",
                    text: "No pairs at this level"
                }
            ];
        }
        function test_report_says_why_no_correlations_are_drawn(data) {
            failOnWarning(/Unable to assign \[undefined\] to QString/);
            const location = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/report_options/pairs"));
            const file = "analysis/analysis.edi";
            if (data.tag === "none-fitted") {
                const saved = SettingsProof.text(location, file);
                const rows = saved.replace(/^\d+ deterministic bank\..*\n/gm, "");
                verify(rows.length < saved.length && SettingsProof.write(location, file, rows), "The saved fit keeps no pair of parameters");
            }
            open(location);
            const chosen = Session.project.correlations;
            // The strongest pair of the fixture is 0.99.
            if (data.tag === "above-the-level")
                chosen.level = 0.999;
            const preview = findChild(page, "report.preview");
            tryVerify(() => preview.model.correlations?.empty_text === data.text, 3000, "The report gives the reason that nothing is drawn");
            tryVerify(() => Render.texts(preview).some(label => label.visible && label.text === data.text), 3000, "The page shows this reason: " + data.text);
            verify(!Render.texts(preview).some(label => label.visible && label.text === "No correlations"), "The page does not fall back to the text without a reason");
        }
        function test_scan_report_structure_figure_is_present() {
            open(ExampleRoots.fixed("pd-neut-cwl_cosio-d20_scan-162f/project"));
            const view = showFigure("report.structure.0");
            verify(view.report !== null, "The actual structure figure uses the report's stored data");
            tryVerify(() => view.current && view.atomCount > 0 && view.cellEdgeCount > 0, 3000, "The scan report structure figure carries current atoms and cell edges from its reported dataset");
        }
        function showFigure(name) {
            const preview = findChild(page, "report.preview");
            verify(preview !== null, "The report exposes its actual figure viewport");
            let figure;
            tryVerify(() => {
                figure = findChild(preview, name);
                if (figure !== null)
                    return true;
                const end = Math.max(0, preview.contentHeight - preview.height);
                preview.contentY = Math.min(end, preview.contentY + preview.height / 2);
                return false;
            }, 10000, "Scrolling near the figure makes the actual report view: " + name);
            return figure;
        }
        function finiteSeries(series) {
            if (!series)
                return false;
            for (let index = 0; index < series.count; ++index)
                if (Number.isFinite(series.at(index).x) && Number.isFinite(series.at(index).y))
                    return true;
            return false;
        }
        function test_scan_report_fitted_calculated_residual_and_bragg_series_are_present() {
            open(ExampleRoots.fixed("pd-neut-cwl_cosio-d20_scan-162f/project"));
            const chart = showFigure("report.pattern.0");
            const controllers = Probe.objectsWithProperty(chart, "calculatedSeries");
            verify(controllers.length > 0, "The scan report creates an actual pattern controller with series targets");
            tryVerify(() => controllers.some(item => item.report !== null && finiteSeries(item.calculatedSeries)), 3000, "The reported scan dataset has calculated points in its actual chart series");
            verify(controllers.some(item => item.report !== null && finiteSeries(item.residualSeries)), "The reported scan dataset has residual points in its actual chart series");
            tryVerify(() => Render.series(chart).some(series => String(series.objectName).startsWith("chart.series.bragg.") && finiteSeries(series)),
                      3000, "The reported scan dataset has finite Bragg ticks in an actual dynamic per-structure series");
        }
    }
}
