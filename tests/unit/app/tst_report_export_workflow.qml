// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import "UiInteraction.js" as Ui
import "ApprovedPalette.js" as Approved
import QtTest
import QtQuick.Controls
import EasyApplication.Gui.Style as EaStyle
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import ReportBoundaryAcceptance 1.0
import "RenderedTable.js" as Render
import "ReportHtmlProof.js" as HtmlProof

Rectangle {
    width: 1300
    height: 1000
    Component {
        id: pageFactory
        ReportPage {}
    }
    TestCase {
        id: test
        name: "ReportExportWorkflow"
        when: windowShown
        property var page
        property var location
        property var webGroup
        SignalSpy {
            id: saveStarts
            signalName: "calculationStarted"
        }
        SignalSpy {
            id: saveFinishes
            signalName: "calculationFinished"
        }
        SignalSpy {
            id: savePublishes
            signalName: "recalculated"
        }
        property var reference: JSON.parse(SettingsProof.repoText("tests/fixtures/report_storage/reference.json"))
        function cleanup() {
            BoundaryProof.clearFailure();
            if (webGroup)
                webGroup.destroy();
            webGroup = null;
            Session.closeProject();
            if (page)
                page.destroy();
            page = null;
        }
        function prepare(text, input) {
            const requested = input || ExampleRoots.fixed("pd-neut-cwl_lbco-hrpt_start-2/project");
            location = SettingsProof.copyProject(String(requested).startsWith("file:") ? requested : Probe.repoUrl(requested));
            if (text !== undefined)
                verify(SettingsProof.write(location, "reports/report.edi", text), "The export witness independently declares the new report file before loading");
            verify(Session.openProject(location), "The export gate opens the actual lbco project through Session: " + Session.lastError);
            tryCompare(Session.project, "calculating", false, 15000, "The export input finishes loading before report operations");
            page = pageFactory.createObject(parent, {
                width: 1300,
                height: 1000,
                current: true
            });
            verify(page !== null && waitForPolish(page), "The real Report page lays out its export controls");
        }
        function group() {
            let value = webGroup;
            if (!value) {
                const pane = Ui.selectSidebarTab(test, page, "basic");
                value = findChild(pane, "group.reportExport");
            }
            verify(value !== null, "The selected Report Main pane exposes Export");
            if (value.collapsed)
                mouseClick(value.titleArea, value.titleArea.width / 2, value.titleArea.height / 2);
            tryCompare(value, "collapsed", false, 1000, "The Export group is open before pointer input");
            return value;
        }
        function box(text) {
            const names = {
                "HTML": "report.writesHtml",
                "PDF": "report.writesPdf",
                "CIF": "report.writesCif",
                "Embed the chart libraries": "report.embedLibraries"
            };
            const value = findChild(group(), names[text] || "");
            verify(value !== null && typeof value.checked === "boolean", "Export exposes its actual format or library checkbox " + (names[text] || text));
            return value;
        }
        function setChecked(value, checked) {
            if (value.checked === checked)
                return;
            const parentGroup = group();
            tryVerify(() => value.visible && value.enabled && value.mapToItem(parentGroup, 0, 0).y + value.height <= parentGroup.height, 2000, "The checkbox clears the expanded Export clip before pointer input");
            mouseClick(value, value.width / 2, value.height / 2);
            tryCompare(value, "checked", checked, 1000, "Actual pointer input changes the export checkbox");
        }
        function button() {
            const buttons = Render.descendants(group()).filter(item => item.text === "Save report" && typeof item.clicked === "function");
            compare(buttons.length, 1, "I36 Export has one Save report action for all ticked formats");
            return buttons[0];
        }
        function saveReport() {
            const action = button();
            verify(action.enabled, "I38 the Save report action is enabled with a ticked format");
            tryVerify(() => action.mapToItem(group(), 0, 0).y + action.height <= group().height, 2000, "Save report clears the expanded clip before its real click");
            mouseClick(action, action.width / 2, action.height / 2);
        }
        function reportName(extension) {
            return "reports/" + Session.project.name + "." + extension;
        }
        function pathField(format) {
            const fields = Render.descendants(group()).filter(item => item.readOnly === true && item.placeholderText !== undefined && item.text !== undefined);
            compare(fields.length, 3, "Export has one actual read-only path control per HTML, PDF and CIF row; actual controls=" + fields.length);
            const checkbox = box(format.toUpperCase());
            const targetY = checkbox.mapToItem(group(), 0, checkbox.height / 2).y;
            fields.sort((a, b) => Math.abs(a.mapToItem(group(), 0, a.height / 2).y - targetY) - Math.abs(b.mapToItem(group(), 0, b.height / 2).y - targetY));
            const field = fields[0], point = field.mapToItem(group(), 0, field.height / 2);
            verify(Math.abs(point.y - targetY) <= Math.max(field.height, checkbox.height) / 2, "Each report path is on its own format's checkbox row: " + format + " actual y=" + point.y + " checkbox y=" + targetY);
            const indicator = checkbox.indicator;
            const labels = Render.descendants(checkbox).filter(item => item.text === format.toUpperCase() && item.paintedWidth !== undefined);
            const inkRight = Math.max(indicator ? indicator.mapToItem(group(), indicator.width, 0).x : 0, ...labels.map(label => label.mapToItem(group(), label.paintedWidth, 0).x));
            verify(point.x >= inkRight - 1, "Each report path follows the visible checkbox indicator and format label; logical checkbox width may extend farther: " + format + " actual field x=" + point.x + " indicator/label right=" + inkRight + " checkbox width=" + checkbox.width + " enabled=" + checkbox.enabled + " opacity=" + field.opacity);
            return field;
        }
        function pathIsRed(format) {
            return String(pathField(format).color) === String(EaStyle.Colors.red);
        }
        function effectiveOpacity(item) {
            let value = 1;
            while (item && item !== page) {
                value *= item.opacity;
                item = item.parent;
            }
            return value;
        }

        SignalSpy {
            id: publicationFailed
            signalName: "saveFailed"
        }
        function browserBoundary() {
            const pane = Ui.selectSidebarTab(test, page, "basic");
            const desktop = findChild(pane, "group.reportExport");
            verify(desktop !== null, "The browser witness starts at the actual Export group");
            desktop.visible = false;
            webGroup = SettingsProof.webExport(desktop.parent, Session.project.report, findChild(page, "report.preview"));
            verify(webGroup !== null && waitForPolish(webGroup), "The actual Export resource reaches its browser capability branch: " + SettingsProof.webExportError);
            verify(webGroup.inBrowser, "The replacement Export group applies browser capability");
            webGroup.savingChanged.connect(() => page.saving = webGroup.saving);
        }
        function test_named_report_paths_follow_current_output_identity_data() {
            const cases = [];
            for (const browser of [false, true])
                for (const format of ["html", "pdf", "cif"])
                    cases.push({
                        tag: (browser ? "browser-" : "desktop-") + format,
                        browser,
                        format
                    });
            return cases;
        }
        function test_named_report_paths_follow_current_output_identity(data) {
            prepare("_edi.schema_version 3\n_report.html true\n_report.pdf false\n_report.html_offline false\n");
            const report = Session.project.report;
            Session.project.name = "former";
            tryVerify(() => BoundaryProof.fullModel(report).name === "former", 2000, "The actual project rename reaches the report model before adding history");
            for (const name of ["former", "middle"])
                verify(SettingsProof.write(location, "reports/" + name + "." + data.format, "independent retained bytes " + name) && BoundaryProof.referenceRow(Session.project, data.format, name + "." + data.format), "The row-identity witness retains two distinct names of one typed format");
            if (data.browser)
                browserBoundary();
            const failures = [];
            function expected(label, name) {
                const field = pathField(data.format), text = String(field.text);
                const wanted = name ? (data.browser ? name : "reports/" + name) : "";
                if (text !== wanted || (!name && !/not saved yet/i.test(field.placeholderText)))
                    failures.push(label + " path=" + text + "; expected=" + wanted);
            }
            Session.project.name = "current";
            tryVerify(() => BoundaryProof.fullModel(report).name === "current", 2000, "The renamed project changes the filename this Save report would write");
            expected("rename before save", null);
            setChecked(box("HTML"), data.format === "html");
            setChecked(box("PDF"), data.format === "pdf");
            setChecked(box("CIF"), data.format === "cif");
            group().saveReport();
            tryVerify(() => report.savedReports.some(row => row.name === "current." + data.format), 15000,
                      "The actual Save report adds the current filename's row beside the older names");
            if (data.format === "cif")
                verify(/^data_\S+/m.test(SettingsProof.text(location, "reports/current.cif")), "The enabled CIF writer produces a real data block");
            expected("after save with several rows", "current." + data.format);
            verify(SettingsProof.remove(location, "reports/former." + data.format), "The historical file is genuinely removed beside the saved current report");
            report.active = false;
            report.active = true;
            expected("missing old file beside current new", "current." + data.format);
            if (pathIsRed(data.format))
                failures.push("A missing old row marks the present current output red");
            const selected = report.savedReports.find(row => row.name === "current." + data.format);
            if (!String(pathField(data.format).ToolTip.text).includes(selected.saved))
                failures.push("The path tooltip shows another named row's time");
            Session.project.name = "next";
            tryVerify(() => BoundaryProof.fullModel(report).name === "next", 2000, "Rename after save changes the current output identity again");
            expected("rename after save", null);
            for (const name of ["former", "middle", "current"])
                if (!report.savedReports.some(row => row.name === name + "." + data.format))
                    failures.push("A retained named row was deleted: " + name);
            compare(failures.length, 0, "Every format and platform selects by the current output name across both renames, multiple retained rows, missing history and the current tooltip; actual " + failures.join("; "));
        }
        function test_app_failed_publication_preserves_bytes_and_successful_rows_data() {
            const cases = [];
            for (const browser of [false, true])
                for (const kind of ["html", "pdf", "settings"])
                    cases.push({
                        tag: (browser ? "browser-" : "desktop-") + kind,
                        browser,
                        kind
                    });
            return cases;
        }
        function modelDifferences(left, right, path = "") {
            if (path === ".generated")
                return [];
            if (left !== null && right !== null && typeof left === "object" && typeof right === "object") {
                const keys = Array.from(new Set([...Object.keys(left), ...Object.keys(right)]));
                let differences = [];
                for (const key of keys)
                    differences = differences.concat(modelDifferences(left[key], right[key], path + "." + key));
                return differences;
            }
            return left === right ? [] : [path + ": " + JSON.stringify(left) + " -> " + JSON.stringify(right)];
        }
        function test_app_failed_publication_preserves_bytes_and_successful_rows(data) {
            const scheme = Approved.getScheme(Preferences);
            Approved.setScheme(Preferences, "earth");
            prepare("_edi.schema_version 3\n_report.html true\n_report.pdf true\n_report.html_offline false\n");
            const report = Session.project.report;
            if (data.browser)
                browserBoundary();
            group().saveReport();
            tryVerify(() => ["html", "pdf"].every(format => SettingsProof.fileFacts(location, reportName(format)).bytes > 100), 15000, "The failure witness starts with actually saved HTML and PDF bytes");
            const html = SettingsProof.fileFacts(location, reportName("html")), pdf = SettingsProof.fileFacts(location, reportName("pdf"));
            const original = report.savedReports.map(row => ({
                        name: row.name,
                        state: row.state
                    }));
            Session.project.title = "Changed content before a late publication failure";
            tryVerify(() => BoundaryProof.fullModel(report).title === Session.project.title, 2000, "The unsaved change reaches the actual report before the failure is armed");
            verify(Session.save(), "The changed report input is persisted before comparing live and reopened tracking states");
            tryCompare(Session.project, "calculating", false, 15000, "Save adoption settles before the late publication failure");
            const beforeDifferences = modelDifferences(BoundaryProof.fullModel(report), BoundaryProof.reopenedModel(location));
            compare(beforeDifferences.length, 0, "The failure witness has identical live and freshly loaded report inputs after project Save; actual " + beforeDifferences.slice(0, 5).join("; "));
            const settings = SettingsProof.text(location, "reports/report.edi");
            publicationFailed.target = report;
            publicationFailed.clear();
            BoundaryProof.armFailure(location, data.kind);
            group().saveReport();
            tryCompare(publicationFailed, "count", 1, 15000, "The real Export action reports the forced late failure");
            BoundaryProof.clearFailure();
            const receipt = SettingsProof.text(location, "failure-receipt");
            verify(receipt.includes(data.kind === "settings" ? "settings-rename" : "write-after-open"), "The app failure reaches its actual post-open write or staged settings rename: " + receipt);
            const afterHtml = SettingsProof.fileFacts(location, reportName("html")), afterPdf = SettingsProof.fileFacts(location, reportName("pdf"));
            const disk = BoundaryProof.reopenedStates(location);
            const changedInputs = modelDifferences(BoundaryProof.fullModel(report), BoundaryProof.reopenedModel(location));
            const failures = [];
            if (changedInputs.length)
                failures.push("After publication, live -> reopened input differences: " + changedInputs.slice(0, 5).join("; "));
            if (data.kind === "html" && (afterHtml.sha256 !== html.sha256 || afterPdf.sha256 !== pdf.sha256))
                failures.push("A failed first-format replacement changed prior report bytes");
            if (data.kind === "pdf") {
                if (afterPdf.sha256 !== pdf.sha256)
                    failures.push("A failed PDF replacement changed its old bytes");
                if (afterHtml.sha256 !== html.sha256 && !disk.some(row => row.name === reportName("html").split('/').pop() && row.state === "current"))
                    failures.push("Successful HTML before failed PDF has no current persisted row");
            }
            if (data.kind === "settings" && SettingsProof.text(location, "reports/report.edi") !== settings)
                failures.push("Failed row publication changed the prior settings bytes");
            const live = report.savedReports.map(row => ({
                        name: row.name,
                        state: row.state
                    }));
            if (JSON.stringify(live) !== JSON.stringify(disk))
                failures.push("Live and reopened row states differ: " + JSON.stringify(live) + " versus " + JSON.stringify(disk));
            if (live.length !== original.length)
                failures.push("A failure duplicated or dropped named tracking rows");
            Approved.setScheme(Preferences, scheme);
            publicationFailed.target = null;
            compare(failures.length, 0, "Desktop and browser export preserve failed-format bytes, retain each successful format's row or roll back, and keep live/persisted state coherent on tracking failure; actual " + failures.join("; "));
        }
        function test_export_path_rows_show_the_saved_file_state_data() {
            return ["not-saved", "current", "out-of-date", "missing", "unticked"].map(state => ({
                        tag: state,
                        state: state
                    }));
        }
        function test_export_path_rows_show_the_saved_file_state(data) {
            prepare(undefined, "tests/fixtures/report_options/pairs");
            Session.project.report.setIncluded("charts", false);
            const html = pathField("html"), pdf = pathField("pdf"), cif = pathField("cif");
            for (const field of [html, pdf, cif]) {
                compare(String(field.text), "", "Before the first explicit Save report each format path is empty");
                verify(/not saved yet/i.test(field.placeholderText), "Before the first report save the path control says not saved yet; actual=" + field.placeholderText);
                const colour = field.placeholderTextColor;
                verify(colour !== undefined && Math.max(colour.r, colour.g, colour.b) - Math.min(colour.r, colour.g, colour.b) < 0.03, "The never-saved placeholder is neutral grey; actual=" + colour);
            }
            if (data.state === "not-saved")
                return;
            setChecked(box("PDF"), true);
            saveReport();
            tryVerify(() => ["html", "pdf"].every(format => SettingsProof.fileFacts(location, reportName(format)).bytes > 100), 15000, "The state gate writes and observes actual HTML and PDF outputs");
            for (const format of ["html", "pdf"]) {
                const field = pathField(format);
                compare(String(field.text), reportName(format), "A saved format shows its exact relative reports/project-name path: " + format);
                compare(String(field.color), String(EaStyle.Colors.themeForeground), "A current report path uses the normal text colour: " + format + " actual=" + field.color);
                const row = Session.project.report.savedReports.find(value => value.format === format);
                verify(row !== undefined && row.saved.length > 0 && String(field.ToolTip.text).includes(row.saved), "The path tooltip shows that actual saved-file record's time: " + format + " actual=" + field.ToolTip.text);
                const before = String(field.text);
                field.forceActiveFocus();
                keyClick(Qt.Key_End);
                keyClick(Qt.Key_X);
                compare(String(field.text), before, "Actual keyboard input cannot edit the read-only report path: " + format);
            }
            const checkedOpacity = effectiveOpacity(html), checkedColour = String(html.color);
            if (data.state === "out-of-date") {
                Session.project.title = "Independently changed after saving both reports";
                tryVerify(() => ["html", "pdf"].every(pathIsRed), 2000, "Changing project content makes both actual saved report paths red before project Save");
                verify(Session.save(), "The edited content saves without regenerating its reports");
            } else if (data.state === "missing") {
                verify(SettingsProof.remove(location, reportName("html")), "The missing-output witness deletes the real saved HTML file");
            } else if (data.state === "unticked") {
                setChecked(box("HTML"), false);
                verify(effectiveOpacity(html) < checkedOpacity || String(html.color) !== checkedColour, "Unticking a saved format visibly dims its read-only path; checked opacity=" + checkedOpacity + " actual=" + effectiveOpacity(html) + " colour=" + html.color);
                verify(SettingsProof.fileFacts(location, reportName("html")).bytes > 100, "Unticking the format retains its actual saved output");
                return;
            } else {
                return;
            }
            page.destroy();
            page = null;
            Session.closeProject();
            verify(Session.openProject(location), "The stale or missing saved report is reopened from its real project folder");
            tryCompare(Session.project, "calculating", false, 15000, "Reopening settles before reading the saved report path state");
            page = pageFactory.createObject(parent, {
                width: 1300,
                height: 1000,
                current: true
            });
            verify(page !== null && waitForPolish(page), "The reopened Report page constructs its actual path rows");
            tryVerify(() => pathIsRed("html"), 2000, "The reopened stale or missing HTML report keeps its relative path and red state");
            compare(String(pathField("html").text), reportName("html"), "A missing or stale output retains the saved path rather than deleting its row");
            if (data.state === "missing")
                compare(String(pathField("pdf").color), String(EaStyle.Colors.themeForeground), "Removing HTML leaves the actual existing PDF current");
            saveReport();
            tryVerify(() => ["html", "pdf"].every(format => String(pathField(format).color) === String(EaStyle.Colors.themeForeground)), 15000, "Save report rewrites missing or stale files and returns both path rows to normal text");
        }
        function test_path_field_geometry_accepts_a_disabled_dimmed_cif_control() {
            webGroup = Qt.createQmlObject(`import QtQuick; import QtQuick.Controls
                Rectangle { width: 260; height: 120; property bool collapsed: false
                    Column { Repeater { model: ["HTML", "PDF", "CIF"]
                        delegate: Item { required property string modelData
                            width: 260; height: 40
                            CheckBox { objectName: "report.writes" + (modelData === "HTML" ? "Html" : modelData === "PDF" ? "Pdf" : "Cif")
                                width: 260; height: 40; text: modelData; enabled: modelData !== "CIF" }
                            TextField { x: 60; y: 4; width: 200; height: 32; readOnly: true
                                enabled: modelData !== "CIF"; opacity: 0.5
                                placeholderText: "not saved yet"; placeholderTextColor: "#888888" }
                        }
                    } }
                }`, parent);
            verify(webGroup !== null && waitForPolish(webGroup), "The independent Qt control reaches three read-only fields including a genuinely disabled dimmed CIF control");
            for (const format of ["html", "pdf", "cif"])
                compare(pathField(format).x, 60, "The geometry observer reads the visible checkbox ink, allowing a wider unused logical click item: " + format);
            compare(pathField("cif").enabled, false, "The independent CIF geometry control remains disabled");
            compare(pathField("cif").opacity, 0.5, "The independent unticked CIF control remains visibly dimmed");
        }
        function test_browser_path_rows_use_the_session_file_state_data() {
            return ["not-saved", "current", "out-of-date"].map(state => ({
                        tag: state,
                        state: state
                    }));
        }
        function test_browser_path_rows_use_the_session_file_state(data) {
            prepare(undefined, "tests/fixtures/report_options/pairs");
            Session.project.report.setIncluded("charts", false);
            browserBoundary();
            const html = pathField("html");
            compare(String(html.text), "", "A fresh browser session reads no saved path before an actual report save");
            verify(/not saved yet/i.test(html.placeholderText), "The fresh browser session displays the grey not-saved placeholder");
            if (data.state === "not-saved")
                return;
            webGroup.saveReport();
            tryVerify(() => SettingsProof.fileFacts(location, reportName("html")).bytes > 100, 15000, "The web UI capability gate still runs the real report writer and observes its session file");
            compare(String(html.text), reportName("html").split('/').pop(), "The browser field shows the report file name rather than a desktop-relative path");
            compare(String(html.color), String(EaStyle.Colors.themeForeground), "The amended web saving rule shows a current session file in normal text");
            const row = Session.project.report.savedReports.find(value => value.format === "html");
            verify(row !== undefined && /downloaded at/i.test(html.ToolTip.text) && String(html.ToolTip.text).includes(row.saved), "The browser path tooltip names the actual download time; actual=" + html.ToolTip.text);
            if (data.state === "out-of-date") {
                Session.project.title = "Changed in the browser after its actual report save";
                tryVerify(() => pathIsRed("html"), 2000, "The amended web rule colours a stale in-browser file red like the desktop");
                verify(SettingsProof.fileFacts(location, reportName("html")).bytes > 100, "A stale browser report remains in the session folder");
            }
        }
        function evolutionWitness(included) {
            prepare(undefined, "tests/fixtures/report_evolution/project");
            const reference = JSON.parse(SettingsProof.repoText("tests/fixtures/report_evolution/reference.json"));
            // The authored results.csv records χ² = 1 without an uncertainty at all three temperatures.
            reference.names.push("fit_result.reduced_chi_square");
            reference.points.push(reference.x.map(x => ({ x: x, y: 1, su: null })));
            const model = Session.project.evolution.parameters;
            const order = [], titles = [];
            compare(model.count, reference.names.length, "Evolution lists the six authored parameters and the reduced chi-square series");
            for (let i = 0; i < model.count; ++i) {
                order.push(model.text(i, "name"));
                Session.project.evolution.currentParameter = i;
                titles.push(Session.project.evolution.yTitle);
            }
            compare(JSON.stringify(order), JSON.stringify(reference.names), "The prior Evolution tab's parameter order matches the independent scan ledger");
            for (const group of ["charts", "correlations", "reflections", "data"])
                Session.project.report.setIncluded(group, false);
            Session.project.report.setIncluded("evolution", included);
            const preview = findChild(page, "report.preview");
            verify(preview !== null && waitForPolish(preview), "The report evolution gate reaches the actual native preview");
            return {
                reference: reference,
                order: order,
                titles: titles,
                preview: preview
            };
        }
        function test_preview_shows_every_evolution_chart_in_order_data() {
            return [
                {
                    tag: "wide",
                    included: true,
                    narrow: false
                },
                {
                    tag: "narrow",
                    included: true,
                    narrow: true
                },
                {
                    tag: "excluded",
                    included: false,
                    narrow: false
                }
            ];
        }
        function test_preview_shows_every_evolution_chart_in_order(data) {
            const witness = evolutionWitness(data.included);
            if (data.narrow) {
                page.width = 650;
                verify(waitForPolish(page), "The narrow preview lays out its actual text column before checking one chart per row");
            }
            const preview = witness.preview;
            tryCompare(Session.project.report, "complete", true, 15000, "The native preview receives the finished report model");
            if (data.included) {
                tryVerify(() => {
                    if (Render.descendants(preview).filter(item => item.objectName === "report.evolution").length === witness.order.length)
                        return true;
                    preview.contentY = Math.min(Math.max(0, preview.contentHeight - preview.height), preview.contentY + preview.height / 2);
                    return false;
                }, 10000, "Scrolling through the report makes each Evolution figure near the viewport");
            }
            const allCharts = Render.descendants(preview).filter(item => item.objectName === "report.evolution");
            const charts = allCharts.filter(item => item.visible);
            const failures = [];
            if (charts.length !== (data.included ? witness.order.length : 0))
                failures.push("recursive report.evolution items=" + allCharts.length + "; visible charts=" + charts.length + "; expected=" + (data.included ? witness.order.length : 0) + "; records=" + JSON.stringify(allCharts.map(item => ({
                            visible: item.visible,
                            width: item.width,
                            height: item.height,
                            series: item.reportSeries || item.reportShown
                        }))));
            for (let i = 0; i < charts.length; ++i) {
                const chart = charts[i];
                const series = chart.reportSeries && typeof chart.reportSeries.name === "string" ? chart.reportSeries : chart.reportShown;
                if (!series || series.name !== witness.order[i])
                    failures.push("chart " + i + " actual reportSeries parameter=" + JSON.stringify(series));
                const points = chart.reportPoints;
                const expected = witness.reference.points[i];
                if (!points || !expected || points.length !== expected.length || expected.some((row, index) =>
                    !matchesCoordinate(points[index]?.x, row.x) || !matchesCoordinate(points[index]?.y, row.y) ||
                    !matchesUncertainty(points[index]?.su, row.su)))
                    failures.push("chart " + i + " numeric points and uncertainties=" + JSON.stringify(points));
                const yTitle = findChild(chart, "report.evolution.title") || findChild(chart, "evolution.title.y"), xTitle = findChild(chart, "evolution.title.x");
                if (!yTitle || yTitle.text !== witness.titles[i] || !xTitle || xTitle.text !== Session.project.evolution.xTitle)
                    failures.push("chart " + i + " native title/units=" + (yTitle ? yTitle.text : null) + "; x=" + (xTitle ? xTitle.text : null));
                const at = chart.mapToItem(preview.contentItem, 0, 0);
                if (i > 0) {
                    const previous = charts[i - 1].mapToItem(preview.contentItem, 0, 0);
                    if (at.y < previous.y + charts[i - 1].height - 1 || Math.abs(at.x - previous.x) > 1 || Math.abs(chart.width - charts[i - 1].width) > 1)
                        failures.push("chart " + i + " does not occupy the next aligned whole row");
                }
            }
            compare(failures.length, 0, "The scan preview shows every free parameter's evolution in tab order, retains titles, axes, points and s.u. bars, uses one chart per row at every width, and leaves Evolution out only when excluded; actual " + failures.join("; "));
        }
        function matchesCoordinate(actual, expected) {
            return Number.isFinite(actual) && Math.abs(actual - expected) <= 1e-9;
        }
        function matchesUncertainty(actual, expected) {
            return expected === null ? actual === null || actual === undefined
                                     : matchesCoordinate(actual, expected);
        }
        function test_browser_observer_reaches_independent_plot_geometry_data() {
            return [
                {
                    tag: "nested",
                    file: "browser-positive.html"
                },
                {
                    tag: "figure-root",
                    file: "browser-positive-root.html"
                }
            ];
        }
        function test_browser_observer_reaches_independent_plot_geometry(data) {
            const reference = JSON.parse(SettingsProof.repoText("tests/fixtures/report_evolution/reference.json"));
            const observed = SettingsProof.htmlEvolutionFacts(Probe.repoUrl("tests/fixtures/report_evolution/" + data.file));
            verify(!observed.error, "The browser observer reaches the independent six-box HTML control: " + observed.error);
            for (const view of ["wide", "narrow"]) {
                const facts = observed[view];
                compare(facts.plots.length, 6, "The actual browser observer sees all six independently declared plot boxes");
                compare(facts.selectors, 0, "The independent hand document contains no parameter selector");
                const columns = view === "wide" ? 2 : 1;
                const expectedWidth = (facts.viewport - 16 - (columns - 1) * 10) / columns;
                for (let i = 0; i < 6; ++i) {
                    const plot = facts.plots[i];
                    compare(plot.traces[0].name, reference.names[i], "The browser observer retains each independent named plot in actual DOM order");
                    fuzzyCompare(plot.box[0], 8 + (i % columns) * (expectedWidth + 10), 0.1, "The browser observer measures the independently declared column x coordinate");
                    fuzzyCompare(plot.box[1], 8 + Math.floor(i / columns) * 170, 0.1, "The browser observer measures the independently declared row y coordinate");
                    fuzzyCompare(plot.box[2], expectedWidth, 0.1, "The browser observer measures actual CSS half widths and the narrow single width");
                    compare(plot.box[3], 160, "The browser observer measures the independent chart height");
                    verify(plot.svgCount > 0, "The browser observer reaches each actual independent vector drawing element");
                }
            }
        }
        function test_saved_html_draws_all_evolution_charts_without_a_selector_data() {
            return [
                {
                    tag: "included",
                    included: true
                },
                {
                    tag: "excluded",
                    included: false
                }
            ];
        }
        function test_saved_html_draws_all_evolution_charts_without_a_selector(data) {
            const witness = evolutionWitness(data.included);
            setChecked(box("Embed the chart libraries"), true);
            saveReport();
            tryVerify(() => SettingsProof.fileFacts(location, reportName("html")).bytes > 100, 15000, "The evolution HTML gate reaches the actual saved offline app report");
            const observed = SettingsProof.htmlEvolutionFacts(SettingsProof.childUrl(location, reportName("html")));
            verify(!observed.error, "An actual browser loads both wide and narrow copies of the saved HTML: " + observed.error);
            const failures = [];
            for (const view of ["wide", "narrow"]) {
                const facts = observed[view];
                verify(facts !== undefined && typeof facts.plots.length === "number", "The browser proves the " + view + " saved report's actual DOM and Plotly plot inventory; actual=" + JSON.stringify(observed));
                if (facts.selectors !== 0)
                    failures.push(view + " parameter selectors=" + facts.selectors);
                const plots = facts.plots, names = [];
                for (const plot of plots)
                    for (const trace of plot.traces)
                        names.push(trace.name);
                if (JSON.stringify(names) !== JSON.stringify(data.included ? witness.order : []))
                    failures.push(view + " actual browser Plotly trace order=" + JSON.stringify(names) + "; DOM figures=" + JSON.stringify(facts.figures) + "; runtime diagnostics=" + JSON.stringify(facts.errors));
                for (let i = 0; i < plots.length; ++i) {
                    const plot = plots[i], trace = plot.traces[0], expected = witness.reference.points[i];
                    const uncertainty = trace?.error_y?.array;
                    if (plot.traces.length !== 1 || !expected ||
                        [trace.x, trace.y, uncertainty].some(values => values?.length !== expected.length) ||
                        expected.some((point, index) => !matchesCoordinate(trace.x[index], point.x) ||
                            !matchesCoordinate(trace.y[index], point.y) ||
                            (point.su === null ? uncertainty[index] !== null : !matchesUncertainty(uncertainty[index], point.su))) ||
                        !trace.error_y?.visible)
                        failures.push(view + " chart " + i + " numeric coordinates/s.u. bars=" + JSON.stringify(plot.traces));
                    if (!plot.xTitle || !plot.xTitle.includes("K") || (plot.title || plot.yTitle) !== witness.titles[i])
                        failures.push(view + " chart " + i + " actual title=" + plot.title + "; y-axis title=" + plot.yTitle + "; expected parameter title=" + witness.titles[i] + "; x-axis/temperature units=" + plot.xTitle);
                    const box = plot.box;
                    if (box[2] <= 0 || box[3] <= 0 || plot.svgCount <= 0)
                        failures.push(view + " chart " + i + " has no nonempty actual vector/canvas drawing");
                    if (box[0] < -1 || box[0] + box[2] > facts.viewport + 1)
                        failures.push(view + " chart " + i + " leaves the actual text viewport " + JSON.stringify(box));
                    if (i > 0) {
                        const previous = plots[i - 1].box;
                        if (box[1] < previous[1] + previous[3] - 1 || Math.abs(box[0] - previous[0]) > 1 || Math.abs(box[2] - previous[2]) > 1)
                            failures.push(view + " chart " + i + " does not occupy the next aligned whole row");
                    }
                }
            }
            compare(failures.length, 0, "The real saved HTML shows every included scan parameter in Evolution tab order with named axes and uncertainty bars, no parameter selector, one chart per row at every width, and no excluded charts; actual " + failures.join("; "));
        }
        function test_pdf_keeps_all_evolution_charts_whole_data() {
            return [
                {
                    tag: "included",
                    included: true
                },
                {
                    tag: "excluded",
                    included: false
                }
            ];
        }
        function test_pdf_keeps_all_evolution_charts_whole(data) {
            const witness = evolutionWitness(data.included);
            setChecked(box("PDF"), true);
            publicationFailed.target = Session.project.report;
            publicationFailed.clear();
            saveReport();
            tryVerify(() => publicationFailed.count > 0 || SettingsProof.fileFacts(location, reportName("pdf")).bytes > 100,
                      15000, "Saving the Evolution PDF returns an actual file or a failure message");
            compare(publicationFailed.count, 0, "The Evolution PDF is saved: " + JSON.stringify(publicationFailed.signalArguments));
            publicationFailed.target = null;
            const facts = SettingsProof.pdfFacts(SettingsProof.childUrl(location, reportName("pdf")));
            verify(!facts.error && facts.pages.length > 0, "The actual evolution PDF is independently readable and nonempty: " + facts.error);
            const draws = [];
            for (let p = 0; p < facts.pages.length; ++p)
                for (const image of facts.pages[p].image_draws)
                    draws.push({
                        page: p,
                        box: facts.pages[p].box,
                        image: image
                    });
            const failures = [], mm = 72 / 25.4;
            if (draws.length !== (data.included ? witness.order.length : 0))
                failures.push("drawn evolution images=" + draws.length + "; expected=" + (data.included ? witness.order.length : 0));
            for (let i = 0; i < draws.length; ++i) {
                const draw = draws[i], image = draw.image, b = image.bounds, clip = image.clip;
                if (b[0] < 25 * mm - 1 || b[2] > 185 * mm + 1 || b[1] < 25 * mm - 1 || b[3] > draw.box[3] - 25 * mm + 1 || b[0] < clip[0] - 0.1 || b[1] < clip[1] - 0.1 || b[2] > clip[2] + 0.1 || b[3] > clip[3] + 0.1)
                    failures.push("chart " + i + " is cut across a page/body clip: " + JSON.stringify(draw));
                if (image.edge_width > 160 * mm + 1)
                    failures.push("chart " + i + " exceeds the 160 mm text column");
                const pixel = Math.max(image.edge_width / image.pixels[0], image.edge_height / image.pixels[1]);
                if (Math.abs(image.edge_width - image.edge_height * image.pixels[0] / image.pixels[1]) > 2 * pixel)
                    failures.push("chart " + i + " lost its actual raster aspect");
                if (i > 0) {
                    const previous = draws[i - 1];
                    if (draw.page < previous.page || (draw.page === previous.page && (b[1] < previous.image.bounds[3] - 1 || Math.abs(b[0] - previous.image.bounds[0]) > 1)))
                        failures.push("chart " + i + " does not occupy the next whole row or page");
                }
            }
            compare(failures.length, 0, "The saved scan PDF contains every included evolution chart, one per row, each whole within its page, preserving aspect, and no evolution images when excluded; actual " + failures.join("; "));
        }
        function test_export_rows_default_formats_and_disabled_actions() {
            prepare();
            const html = box("HTML"), pdf = box("PDF"), cif = box("CIF"), embed = box("Embed the chart libraries");
            compare(html.checked, true, "I34 absent formats select HTML");
            compare(pdf.checked, false, "I34 absent formats leave PDF unticked");
            compare(cif.checked, false, "I34 absent formats leave CIF unticked");
            compare(cif.enabled, true, "The shipped CIF writer is selectable");
            // Each format has a path row. The HTML row also holds its own Embed option.
            const h = html.mapToItem(group(), 0, 0), p = pdf.mapToItem(group(), 0, 0), c = cif.mapToItem(group(), 0, 0), e = embed.mapToItem(group(), 0, 0);
            verify(p.y > h.y && c.y > p.y, "Each export format has its own HTML, PDF, CIF row in that order");
            verify(Math.abs(e.y + embed.height / 2 - h.y - html.height / 2) <= 1,
                   "Embed belongs to the HTML row");
            const htmlPath = pathField("html");
            verify(e.x >= htmlPath.mapToItem(group(), htmlPath.width, 0).x,
                   "The HTML path and Embed option do not overlap");
            verify(embed.text.includes("Embed") && embed.ToolTip.text.includes("HTML"),
                   "The Embed option identifies what it changes about the HTML report");
            verify(html.mapToItem(group(), 0, 0).y < pdf.mapToItem(group(), 0, 0).y, "I38 the HTML row precedes the PDF row");
            setChecked(embed, true);
            setChecked(html, false);
            compare(embed.enabled, false, "I38 unticking HTML disables Embed");
            compare(embed.checked, true, "I38 disabling Embed preserves its stored choice");
            compare(button().enabled, false, "I38 no ticked format disables Save report");
            setChecked(pdf, true);
            compare(button().enabled, true, "I38 a PDF selection enables the same Save report action");
            setChecked(pdf, false);
            setChecked(cif, true);
            compare(button().enabled, true, "A CIF selection enables the same Save report action");
        }
        function test_project_save_writes_settings_only_and_preserves_unchanged_bytes_and_time() {
            prepare();
            setChecked(box("Embed the chart libraries"), true);
            verify(Session.save(), "I35 project Save writes the changed report setting");
            verify(/_report\.html_offline\s+true/.test(SettingsProof.text(location, "reports/report.edi")), "I34 Embed is written in reports/report.edi");
            compare(SettingsProof.fileFacts(location, reportName("html")).bytes, undefined, "I35 project Save creates no HTML report");
            compare(SettingsProof.fileFacts(location, reportName("pdf")).bytes, undefined, "I35 project Save creates no PDF report");
            const before = SettingsProof.fileFacts(location, "reports/report.edi");
            verify(Session.save(), "I35 unchanged project Save succeeds");
            compare(JSON.stringify(SettingsProof.fileFacts(location, "reports/report.edi")), JSON.stringify(before), "I35 unchanged settings retain exact bytes, size and modification time after publish");
        }
        function test_report_text_tab_reads_the_report_owned_file_and_legacy_boxes_use_defaults() {
            const legacy = reference.legacy.join("\n") + "\n";
            prepare("_edi.schema_version 3\n_report.html true\n_report.pdf false\n_report.html_offline false\n_report.excluded \"\"\n");
            verify(SettingsProof.write(location, "project.edi", SettingsProof.text(location, "project.edi") + legacy), "I34 the legacy witness contains all seven retired lines");
            Session.closeProject();
            verify(Session.openProject(location), "I34 legacy lines remain valid syntax rather than refused known-category items");
            compare(box("HTML").checked, true, "I34 the new file's HTML wins over legacy false");
            compare(box("PDF").checked, false, "I34 the new file's PDF wins over legacy true");
            compare(box("Embed the chart libraries").checked, false, "I34 the new file's online choice wins over legacy Embed");
            const tab = findChild(page, "sideBar.tab.text");
            verify(tab !== null && tab.enabled, "I34 the real Report page offers its Text tab");
            mouseClick(tab, tab.width / 2, tab.height / 2);
            tryVerify(() => findChild(page, "text.view") !== null, 1000, "I34 the actual Text editor is loaded");
            const editor = findChild(page, "text.view");
            verify(editor.text.includes('_report.excluded ""') && !editor.text.includes('_report.tex true'), "I34 Report Text shows the report-owned file rather than the legacy project record");
        }
        function test_pdf_observer_is_qualified_against_independent_multipage_text_and_image() {
            const witness = SettingsProof.pdfWitness();
            verify(!witness.error, "The independent PDF observer parses a separately written Qt witness: " + witness.error);
            compare(witness.pages.length, 2, "The independent PDF witness reaches both pages");
            verify(witness.text.includes("Short name lbco_hrpt_s2") && witness.text.includes("Second page"), "The PDF observer extracts Unicode text from both witness pages");
            verify(Object.values(reference.correlation_rgb).every(colour => witness.colours.includes(colour)), "The independent PDF observer extracts all three hand-declared correlation colour operators");
            verify(witness.images > 0, "The PDF observer identifies a real witness image object");
            for (const p of witness.pages)
                compare(JSON.stringify(p.box), JSON.stringify(reference.pdf.media_box), "The qualified PDF observer measures Qt's actual A4 MediaBox");
            const fragments = witness.pages[0].lines.filter(row => row.text.includes("Short"));
            verify(fragments.length > 0 && Math.abs(fragments[0].size - reference.pdf.body_pt) < 0.1, "The qualified PDF observer resolves font size through PDF transforms");
        }
        function test_app_save_report_writes_a4_pdf_with_extractable_text_figures_and_page_numbers() {
            prepare();
            setChecked(box("PDF"), true);
            saveReport();
            tryVerify(() => SettingsProof.fileFacts(location, reportName("pdf")).bytes > 100, 15000, "I36 the app writes an actual PDF in the project's reports folder");
            const facts = SettingsProof.pdfFacts(SettingsProof.childUrl(location, reportName("pdf")));
            verify(!facts.error, "I41 the actual app PDF is independently readable: " + facts.error);
            verify(facts.pages.length > 0 && facts.images > 0, "I41 the PDF contains A4 pages and image figures");
            verify(facts.text.includes("Short name") && facts.text.includes("lbco_hrpt_s2"), "I41 the PDF summary is extractable text rather than a screenshot");
            const margin = reference.pdf.margin_mm * 72 / 25.4;
            for (let i = 0; i < facts.pages.length; ++i) {
                const p = facts.pages[i];
                compare(JSON.stringify(p.box), JSON.stringify(reference.pdf.media_box), "I41 every actual PDF page has Qt's rounded 595 by 842 point A4 box");
                const footer = p.lines.filter(row => row.text === String(i + 1) && row.y > 770);
                verify(footer.length > 0 && Math.abs(footer[0].x - 595 / 2) < 12, "I41 every page has its sequential number centred below the body");
                const body = p.fragments.filter(row => row.text.trim() !== "" && row.y < 770);
                verify(body.every(row => row.x >= margin - 1 && row.x <= 595 - margin + 1), "I41 body text lies inside the independently derived 25 mm side margins");
            }
            verify(facts.pages.some(p => p.fragments.some(row => row.text.trim() !== "" && Math.abs(row.size - reference.pdf.body_pt) < 0.1)), "I41 the body uses the reference's 10.04 point font");
        }
        function test_pdf_correlation_table_uses_the_signed_reference_colours() {
            prepare(undefined, "tests/fixtures/report_storage/signed");
            setChecked(box("PDF"), true);
            saveReport();
            tryVerify(() => SettingsProof.fileFacts(location, reportName("pdf")).bytes > 100, 15000, "I40 the signed PSD fixture reaches an actual PDF report");
            const facts = SettingsProof.pdfFacts(SettingsProof.childUrl(location, reportName("pdf")));
            verify(!facts.error, "I40 the signed correlation PDF is independently readable: " + facts.error);
            verify(Object.values(reference.correlation_rgb).every(colour => facts.colours.includes(colour)), "I40 coefficients minus one, zero and one use the independent red, white and blue in the PDF table");
        }
        function test_saved_pdf_figures_fit_the_text_column_whole_data() {
            return [
                {
                    tag: "ordinary",
                    longDescription: false
                },
                {
                    tag: "page-break",
                    longDescription: true
                }
            ];
        }
        function test_saved_pdf_figures_fit_the_text_column_whole(data) {
            prepare();
            if (data.longDescription)
                Session.project.description = Array.from({
                    length: 36
                }, (_, i) => "Independent pagination line " + (i + 1) + ": " + "a complete figure moves to the following page with its entire frame ".repeat(2)).join("\n");
            setChecked(box("PDF"), true);
            saveReport();
            tryVerify(() => SettingsProof.fileFacts(location, reportName("pdf")).bytes > 100, 15000, "The figure-bounds witness reaches the actual saved app PDF");
            const facts = SettingsProof.pdfFacts(SettingsProof.childUrl(location, reportName("pdf")));
            verify(!facts.error, "The saved PDF figure matrices and clip bounds are independently readable: " + facts.error);
            if (data.longDescription)
                verify(facts.text.includes("Independent pagination line 36"), "The saved long-description PDF actually reaches its final declared pagination line");
            const mm = 72 / 25.4, left = 25 * mm, right = left + 160 * mm;
            let figures = 0;
            const failures = [];
            for (let pageIndex = 0; pageIndex < facts.pages.length; ++pageIndex) {
                const page = facts.pages[pageIndex];
                verify(page.image_draws !== undefined && typeof page.image_draws.length === "number", "Each saved PDF page exposes its actual drawn image placements; actual=" + JSON.stringify(page));
                for (const image of page.image_draws) {
                    ++figures;
                    const b = image.bounds, clip = image.clip;
                    if (b[0] < left - 1 || b[2] > right + 1)
                        failures.push("160 mm column: page=" + pageIndex + " bounds=" + JSON.stringify(b));
                    if (b[1] < 25 * mm - 1 || b[3] > page.box[3] - 25 * mm + 1)
                        failures.push("whole page: page=" + pageIndex + " bounds=" + JSON.stringify(b));
                    if (b[0] < clip[0] - 0.1 || b[1] < clip[1] - 0.1 || b[2] > clip[2] + 0.1 || b[3] > clip[3] + 0.1)
                        failures.push("cropped: page=" + pageIndex + " bounds=" + JSON.stringify(b) + " clip=" + JSON.stringify(clip));
                    // Allow one-pixel quantisation on both raster extents.
                    const pixel = Math.max(image.edge_width / image.pixels[0], image.edge_height / image.pixels[1]);
                    if (Math.abs(image.edge_width - image.edge_height * image.pixels[0] / image.pixels[1]) > 2 * pixel)
                        failures.push("aspect: page=" + pageIndex + " scales=" + image.edge_width + "/" + image.edge_height + " pixels=" + JSON.stringify(image.pixels));
                    if (data.longDescription && pageIndex === 0)
                        failures.push("long-description figure did not move whole beyond the first page");
                }
            }
            verify(figures >= 2, "The bounds gate reaches both actual structure and pattern figures rather than an empty PDF");
            compare(failures.length, 0, "Every saved PDF figure with its frame fits the 160 mm column and page whole, keeps its aspect and is never clipped; actual failures: " + failures.join("; "));
        }
        function test_unticking_pdf_keeps_its_file_and_row_and_save_as_copies_both_reports() {
            prepare();
            const pdf = box("PDF");
            setChecked(pdf, true);
            saveReport();
            tryVerify(() => SettingsProof.fileFacts(location, reportName("pdf")).bytes > 100, 15000, "I36 the app first reaches a real PDF output");
            const pdfName = reportName("pdf"), htmlName = reportName("html");
            const oldPdf = SettingsProof.fileFacts(location, pdfName);
            setChecked(pdf, false);
            saveReport();
            compare(SettingsProof.fileFacts(location, pdfName).sha256, oldPdf.sha256, "I36 unticking PDF never deletes or rewrites its saved file");
            verify(SettingsProof.text(location, "reports/report.edi").includes(pdfName.split('/').pop()), "I36 the unticked PDF retains its saved-file row");
            const oldRecord = SettingsProof.text(location, "reports/report.edi");
            const oldHtml = SettingsProof.fileFacts(location, htmlName);
            const destination = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "saved-project");
            verify(String(destination) !== "", "I35 Save as uses a genuinely empty independent destination folder");
            verify(Session.saveAs(destination), "I35 the app Save as publishes a different project folder");
            compare(SettingsProof.text(destination, "reports/report.edi"), oldRecord, "I35 Save as copies report settings and both saved-file rows byte for byte");
            compare(SettingsProof.fileFacts(destination, pdfName).sha256, oldPdf.sha256, "I35 Save as copies the original PDF without generating it");
            compare(SettingsProof.fileFacts(destination, htmlName).sha256, oldHtml.sha256, "I35 Save as copies the original HTML without generating it");
            compare(SettingsProof.text(location, "reports/report.edi"), oldRecord, "I35 Save as leaves the source report record untouched");
            tryVerify(() => ["pdf", "html"].every(format => String(pathField(format).text) === reportName(format)), 2000, "I35 the new folder's Export fields reach both copied report paths");
            verify(["pdf", "html"].every(format => String(pathField(format).color) === String(EaStyle.Colors.themeForeground)), "I35 both copied report paths remain normal after Save as changes only the path and metadata time");
        }
        function test_html_geometry_observer_reaches_the_actual_prior_producers() {
            const mesh = {
                positions: [1, 0, 0, 0, 1, 0, 0, 0, 1], normals: [1, 0, 0, 0, 1, 0, 0, 0, 1],
                colours: [1, 0, 0, 0, 0, 1, 0, 0, 1], indices: [0, 1, 2]
            };
            const html = SettingsProof.repoText("data/report/report.js");
            const facts = HtmlProof.observe(html, mesh,
                [{ element: "red", color: "#ff0000" }, { element: "blue", color: "#0000ff" }]);
            verify(!facts.error, "The actual renderer uploads a native mesh and draws the structure legend: " + facts.error);
            for (const key of ["positions", "normals", "colours", "indices"])
                compare(facts[key], mesh[key], "The actual renderer uploads the independent " + key + " exactly");
            compare(facts.legend, [
                { color: "#ff0000", mark: "ed:atom-sites", text: "red" },
                { color: "#0000ff", mark: "ed:atom-sites", text: "blue" }
            ], "The actual legend renderer uses each supplied colour, icon and label");
        }
        function test_saved_html_carries_executable_split_spheres_and_series_coloured_legend() {
            const input = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-cwl_lbco-hrpt_start-2/project"));
            const path = "structures/lbco.edi", text = SettingsProof.text(input, path);
            const la = "La La 0. 0. 0. a 1 0.5 0.5() Biso", ba = "Ba Ba 0. 0. 0. a 1 0.5 0.5 Biso";
            verify(text.includes(la) && text.includes(ba), "The authored common site is found at the origin");
            verify(SettingsProof.write(input, path, text.replace(la, "La La 0. 0. 0. a 1 0.25 0.5() Biso")
                .replace(ba, "Ba Ba 0. 0. 0. a 1 0.75 0.5 Biso\nSr Sr 0. 0. 0. a 1 0.0 0.5 Biso")),
                "The fixture authors one quarter La, three quarters Ba, and zero Sr at the same site");
            prepare(undefined, input);
            setChecked(box("Embed the chart libraries"), true);
            saveReport();
            tryVerify(() => SettingsProof.fileFacts(location, reportName("html")).bytes > 100, 15000,
                      "The geometry gate consumes an actual saved HTML report");
            const url = SettingsProof.childUrl(location, reportName("html"));
            const structure = SettingsProof.htmlModel(url).structures?.find(part => part.id === "lbco");
            const variant = structure?.browser?.variants?.jmol?.asymmetric;
            verify(variant?.shared && variant.legend.length === 5, "The actual HTML projects the native asymmetric shared mesh and all declared legend rows");
            compare(structure.browser.schemes[0].token, "jmol", "The saved report opens in the first Jmol scheme");
            const facts = HtmlProof.observe(SettingsProof.text(location, reportName("html")), variant.shared, variant.legend);
            verify(!facts.error, "The saved HTML uploads its native mesh and produces its legend: " + facts.error);
            const legendNames = ["La", "Ba", "Sr", "Co", "O"];
            // ADR-0047 adjusts the element colours on the report's white paper. The mesh keeps the element palette.
            const jmolLegend = ["#5EC2ED", "#00C900", "#00D400", "#F090A0", "#FF0D0D"];
            compare(facts.legend, legendNames.map((text, i) => ({color: jmolLegend[i], mark: "ed:atom-sites", text})),
                    "The report's Jmol legend retains the exact readable colour, symbol and atom icon for each element");
            const bounds = facts.positions.length;
            verify(bounds > 0 && bounds % 3 === 0 && facts.normals.length === bounds && facts.colours.length === bounds,
                   "Every shared sphere vertex has a position, normal and colour");
            verify(facts.indices.length > 0 && facts.indices.length % 3 === 0 &&
                   facts.indices.every(i => Number.isInteger(i) && i >= 0 && i < bounds / 3),
                   "The exported shared wedge mesh uploads real in-range triangle indices");
            const frame = structure.scene.frame;
            const [u, v, w] = frame.view_up;
            const [a, b, c] = frame.view_direction;
            const right = [v*c - w*b, w*a - u*c, u*b - v*a];
            const radius = 0.3 * Math.sqrt(2.15); // ADR-0022's atom scale and the major Ba covalent radius.
            const linear = hex => [1, 3, 5].map(i => {
                const channel = parseInt(hex.slice(i, i + 2), 16) / 255;
                return channel <= 0.04045 ? channel / 12.92 : ((channel + 0.055) / 1.055) ** 2.4;
            });
            const laColour = linear("#70D4FF"), baColour = linear("#00C900");
            let laCount = 0, baCount = 0;
            const dot = (p, q) => p.reduce((sum, component, i) => sum + component * q[i], 0);
            for (let i = 0; i < bounds; i += 3) {
                const at = facts.positions.slice(i, i + 3), normal = facts.normals.slice(i, i + 3);
                verify(Math.abs(Math.hypot(...at) - radius) < 0.00001,
                       "Every shared-site vertex lies on the independently sized Ba sphere at the origin");
                verify(normal.every((value, j) => Math.abs(value * radius - at[j]) < 0.00001), "The shared-site normals are radial");
                const rgb = facts.colours.slice(i, i + 3), onLa = rgb.every((value, j) => Math.abs(value - laColour[j]) < 0.00001);
                const x = dot(at, frame.view_up), y = dot(at, right);
                if (onLa) {
                    verify(x >= -0.00001 && y >= -0.00001, "The La quarter sector lies on the expected side of the home-view planes");
                    ++laCount;
                } else {
                    verify(rgb.every((value, j) => Math.abs(value - baColour[j]) < 0.00001), "The remaining wedges are Ba, with no wedge for zero-occupancy Sr");
                    verify(x <= 0.00001 || y <= 0.00001, "The Ba sector stays out of the La quarter-sector interior");
                    ++baCount;
                }
            }
            verify(laCount > 0 && baCount > laCount * 2, "Both occupancies have geometry, with the larger share assigned to Ba");
            const browser = SettingsProof.htmlStructureFacts(url);
            const browserLog = "\nBrowser output:\n" + (browser.browser_log || "(empty)");
            verify(!browser.error, "An actual browser opens the saved HTML and draws its structure: "
                   + browser.error + browserLog);
            const asRgb = hex => "rgb(" + [1, 3, 5].map(i => parseInt(hex.slice(i, i + 2), 16)).join(", ") + ")";
            const expected = legendNames.map((text, i) => ({text, color: asRgb(jmolLegend[i]), icon: true}));
            for (const viewport of ["wide", "narrow"]) {
                const actual = browser[viewport];
                const diagnostics = "\nPage errors: " + JSON.stringify(actual?.errors || [])
                                  + "\nWebGL context messages: " + JSON.stringify(actual?.contextMessages || [])
                                  + browserLog;
                verify(actual?.structureInstrumentation && actual.ready && actual.structures.length === 1
                       && actual.structures[0].canvases.some(canvas => canvas.draws > 0),
                       "The actual browser draws the native structure in the " + viewport + " report" + diagnostics);
                const observed = actual.structures[0].legend.map(row => ({text: row.text, color: row.color, icon: row.icon}));
                compare(observed, expected, "The " + viewport + " browser DOM retains the element legend" + diagnostics);
            }
        }
        function test_report_after_project_save_adopts_rounded_values_and_stays_current() {
            const input = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-cwl_lbco-hrpt_start-2/project"));
            const structureFile = "structures/lbco.edi";
            const original = SettingsProof.text(input, structureFile);
            verify(original.includes("_cell.length_a 3.88()"), "The save-adoption witness reaches the real authored cell token before changing it");
            verify(SettingsProof.write(input, structureFile, original.replace("_cell.length_a 3.88()", "_cell.length_a 5.03641(0.0692616)")), "A hand-declared fitted cell has nontrivial IUCr rounding, independent of any fit output");
            prepare("_edi.schema_version 3\n_report.html true\n_report.pdf false\n_report.html_offline false\n", input);
            const project = Session.project, parameter = project.currentStructure.cell.lengthA;
            compare(parameter.value, 5.03641, "The app first loads the unrounded authored cell value");
            const undoBefore = project.canUndo;
            [saveStarts, saveFinishes, savePublishes].forEach(spy => {
                spy.target = project;
                spy.clear();
            });
            verify(saveStarts.valid && saveFinishes.valid && savePublishes.valid, "The save observer reaches actual worker start/finish and publication signals, without using busy state as a count proxy");
            verify(Session.save(), "The actual app project Save succeeds before saving its report");
            tryCompare(project, "calculating", false, 15000, "The one post-save calculation settles before taking the report");
            // The project uses two significant digits for s.u.: 0.0692616 rounds up to 0.070.
            verify(/^_cell\.length_a\s+5\.036\(70\)$/m.test(SettingsProof.text(location, structureFile)),
                   "The disk records the value to the thousandth set by its two-digit uncertainty");
            compare(parameter.value, 5.036, "The already-open cell view adopts the independent file-rounded value; actual=" + parameter.value);
            compare(parameter.uncertainty, 0.07, "The already-open cell view adopts the upward IUCr s.u.; actual=" + parameter.uncertainty);
            compare(saveStarts.count, 0, "Adopting the staged save does not queue a second calculation worker");
            compare(saveFinishes.count, 0, "Adopting the staged save does not finish a second calculation worker");
            compare(savePublishes.count, 1, "Successful project Save publishes its coherent saved-value calculation once; actual=" + savePublishes.count);
            compare(project.modified, false, "File-value adoption leaves the project saved, rather than introducing a new edit");
            compare(project.canUndo, undoBefore, "File-value adoption introduces no extra undo step");
            saveReport();
            tryVerify(() => SettingsProof.fileFacts(location, reportName("html")).bytes > 100, 15000, "The app really saves HTML immediately after the project Save");
            const name = reportName("html"), savedLocation = location;
            page.destroy();
            page = null;
            Session.closeProject();
            prepare(undefined, savedLocation);
            compare(Session.project.currentStructure.cell.lengthA.value, 5.036, "The reopened app sees precisely the saved cell used by its report");
            tryVerify(() => !pathIsRed("html"), 2000, "The actual saved report remains current after reopening; actual path colour=" + pathField("html").color);
            verify(SettingsProof.fileFacts(location, name).bytes > 100, "The current mark describes a real saved HTML file rather than a missing-file placeholder");
            [saveStarts, saveFinishes, savePublishes].forEach(spy => spy.target = null);
        }
        function test_unsaved_content_edits_mark_saved_reports_stale_then_reopen_keeps_the_mark() {
            prepare();
            saveReport();
            tryVerify(() => SettingsProof.fileFacts(location, reportName("html")).bytes > 100, 15000, "I37 staleness is exercised after a real report save");
            Session.project.title = "Changed unsaved report title";
            compare(Session.project.modified, true, "I37 the witness reaches an unsaved content change");
            tryVerify(() => pathIsRed("html"), 2000, "I37 the Export path turns red before project Save");
            verify(Session.save(), "I37 the changed project is persisted without regenerating reports");
            const original = location;
            Session.closeProject();
            verify(Session.openProject(original), "I37 the saved changed project reopens");
            tryVerify(() => pathIsRed("html"), 2000, "I37 the out-of-date mark survives reopening");
            saveReport();
            tryVerify(() => String(pathField("html").color) === String(EaStyle.Colors.themeForeground), 2000, "I37 Save report replaces the stale digest and clears its mark");
            verify(SettingsProof.remove(location, reportName("html")), "I37 the witness removes the actual saved output");
            Session.closeProject();
            verify(Session.openProject(original), "I37 the project with a missing saved output reopens");
            tryVerify(() => pathIsRed("html"), 2000, "I37 reopening keeps a missing file path and colours it red");
        }
    }
}
