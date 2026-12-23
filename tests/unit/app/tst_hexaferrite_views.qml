// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "HexaferriteViews"
    when: windowShown
    property var app

    Component { id: windowFactory; Main {} }

    function init() {
        Session.closeProject();
        Preferences.resetToDefaults();
        app = windowFactory.createObject(null, {width: 1280, height: 800, visible: true});
        verify(app !== null, "The view checks need the real workflow window");
        openTutorial();
    }

    function openTutorial() {
        const archive = Probe.repoUrl("website/surfaces/docs/assets/lessons/hexaferrite_superhrpd.zip");
        verify(Session.openProject(archive), "The owner's four-pattern hexaferrite case opens from the tutorial archive: " + Session.lastError);
        compare(Session.project.experiments.count, 4, "The opened case has the four measured patterns in the task brief");
    }

    function cleanup() {
        Session.closeProject();
        if (app)
            app.destroy();
        app = null;
        Preferences.resetToDefaults();
    }

    function test_unchanged_report_survives_switching_pages() {
        const folder = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "full-report-project");
        verify(Session.saveAs(folder), "Copy the complete four-pattern tutorial archive to a private writable project");
        tryVerify(() => SettingsProof.fileObservation(folder, "project.edi").exists &&
                  Session.project && !Session.project.calculating, 15000,
                  "All tutorial measurements are available in the private project before observing the report");
        // The tutorial's project.edi supplies the title and description. It has no author, so add one through
        // the public project property before any Report has been opened.
        const expectedTitle = "SrCo₂Fe₁₆O₂₇ and CoFe₂O₄ · SuperHRPD and synchrotron";
        const expectedAuthors = "Ada Example and Lin Example";
        const expectedSummary = "Joint neutron time-of-flight and synchrotron X-ray powder diffraction";
        Session.project.authors = expectedAuthors;
        const opening = Date.now();
        Ui.click(test, Probe, app, "appBar.tab.report");
        tryVerify(() => Ui.control(Probe, app, "report.preview") !== null, 15000,
                  "Opening the Report tab exposes the actual preview");
        const top = Ui.control(Probe, app, "report.preview");
        const original = Ui.page(app).item;
        verify(waitForRendering(top), "The Report preview reaches a rendered frame");
        const title = findChild(top, "report.preview.title");
        verify(title && Ui.rendered(title), "Packet item 3: the first rendered frame paints the title");
        compare(title.text.replace(/\u00a0/g, " ").replace(/\u2060/g, ""), expectedTitle, "The first frame names the actual tutorial project");
        for (const expected of [expectedAuthors, expectedSummary])
            verify(Render.texts(top).some(item => Ui.rendered(item) && item.text.replace(/\u00a0/g, " ").replace(/\u2060/g, "") === expected),
                   "Packet item 3: the first frame paints the authored metadata: " + expected);
        verify(Render.texts(top).some(item => Ui.rendered(item) && /Project summary$/.test(item.text)),
               "The summary heading is already visible in the first frame");
        const tablesReady = record => record.categories && record.categories.some(category =>
            category.rows.length > 0 || (category.table?.row_count ?? category.table?.rows?.length ?? 0) > 0);
        verify(!(top.model.experiments ?? []).some(tablesReady),
               "The first populated header arrives before the experiment tables, even if their headings already exist");
        console.info("HEXAFERRITE_REPORT_FIRST_FRAME_MS " + (Date.now() - opening));
        const patternName = /^report\.pattern\.\d+$/;
        const patterns = () => Render.descendants(top).filter(item => patternName.test(item.objectName));
        compare(patterns().length, 0, "Opening at the title leaves offscreen pattern charts unbuilt");
        const heading = showTypeTable(top, "high_angle", "neutron", /^time[- ]of[- ]flight$/);
        checkDataExcluded(top);
        const records = top.model.experiments ?? [];
        verify(["low_angle", "ninety_degree", "sxrd"].some(name => !records.some(record =>
            record.id === name && tablesReady(record))),
               "Review 9 F4: at least one later bank's report tables remain unbuilt when the first is usable");
        top.contentY = heading.mapToItem(top.contentItem, 0, 0).y;
        let first;
        tryVerify(() => {
            first = patterns().find(item => Ui.rendered(item));
            return first !== undefined;
        }, 15000, "Scrolling to a measured bank constructs its visible pattern chart");
        Ui.click(test, Probe, app, "appBar.tab.analysis");
        tryVerify(() => Ui.page(app).item !== original, 5000, "Navigating away selects a different workflow page");
        Ui.click(test, Probe, app, "appBar.tab.report");
        tryVerify(() => Ui.control(Probe, app, "report.preview") !== null, 15000,
                  "The unchanged Report is visible again");
        compare(Ui.page(app).item, original, "Reopening an unchanged Report keeps its page instance");
        compare(Ui.control(Probe, app, "report.preview"), top,
                "Reopening an unchanged Report keeps the rendered preview instance");
        tryVerify(() => patterns().some(item => item === first), 2000,
                  "Reopening an unchanged Report reuses the already rendered pattern chart");

        const report = Session.project.report;
        report.setIncluded("data", true);
        verify(!report.hidden.includes("data"), "Opt into measured Data for the saved report's point counts");
        report.writesHtml = true;
        report.writesPdf = false;
        report.writesCif = false;
        Ui.expandGroup(test, Probe, app, "group.reportExport");
        tryVerify(() => !!Ui.find(Ui.page(app), "report.save", true), 5000,
                  "The actual Report page exposes Save report for the private project");
        Ui.click(test, Probe, app, "report.save");
        let html;
        tryVerify(() => {
            const saved = report.savedReports.find(entry => entry.format.toLowerCase() === "html");
            if (!saved) return false;
            const file = SettingsProof.fileObservation(folder, "reports/" + saved.name);
            html = file.text;
            return file.exists && /<\/html>/.test(html);
        }, 30000, "Save report publishes a finished HTML document");
        // Row counts transcribed from the four measured loops inside the committed tutorial ZIP.
        for (const [bank, points] of Object.entries({
            high_angle: "9952", low_angle: "5746", ninety_degree: "9951", sxrd: "147500"
        })) {
            const headingMatch = Array.from(html.matchAll(/<h3\b[^>]*>[\s\S]*?<\/h3>/gi)).find(match =>
                match[0].replace(/<[^>]+>/g, "").trim().endsWith(bank));
            verify(headingMatch, "The exported report has a real heading for bank " + bank);
            const section = html.slice(headingMatch.index + headingMatch[0].length).split(/<h[23][ >]/i)[0];
            let foundPoints = false;
            let rows = 0;
            for (const match of section.matchAll(/<tr\b[^>]*>[\s\S]*?<\/tr>/gi)) {
                if (match[0].replace(/<[^>]+>|&nbsp;|&#160;|[\s,]/g, "") === "Points" + points)
                    foundPoints = true;
                if (++rows > 1 && foundPoints)
                    break;
            }
            verify(foundPoints, "Full export retains the authored measurement count for " + bank + " even without scrolling there");
            verify(rows > 1, "The published section carries more than a heading and one count");
        }

        // A fresh worker must follow the demand for the final bank instead of walking
        // every preceding bank. The new project gives this part no warm preview.
        Ui.click(test, Probe, app, "appBar.tab.project");
        Session.closeProject();
        openTutorial();
        const liveReport = Session.project.report;
        verify(liveReport.hidden.includes("data"), "Contents excludes measured Data on the fresh preview");
        Ui.click(test, Probe, app, "appBar.tab.report");
        let preview;
        tryVerify(() => (preview = Ui.control(Probe, app, "report.preview")) && preview !== top, 10000,
                  "A new tutorial open exposes a fresh Report preview");
        const requested = bankHeading(preview, "sxrd");
        const reportParts = model => [...(model.structures ?? []), ...(model.experiments ?? [])];
        verify(!reportParts(preview.model).some(tablesReady),
               "The last bank can be selected from the layout before any structure or bank table is prepared");
        let firstReadyBanks = [];
        const recordReady = () => {
            if (firstReadyBanks.length === 0)
                firstReadyBanks = reportParts(liveReport.model).filter(tablesReady).map(record => record.id);
        };
        liveReport.modelChanged.connect(recordReady);
        try {
            preview.contentY = requested.mapToItem(preview.contentItem, 0, 0).y;
            showTypeTable(preview, "sxrd", /^x[- ]ray$/, /^constant wavelength$/);
            tryVerify(() => firstReadyBanks.length > 0, 5000, "The report publishes its first bank's prepared table");
            compare(firstReadyBanks, ["sxrd"], "The visible last bank is prepared before any earlier offscreen structure or bank");
            checkDataExcluded(preview);
        } finally {
            liveReport.modelChanged.disconnect(recordReady);
        }
    }

    function bankHeading(preview, bank) {
        let heading;
        tryVerify(() => {
            heading = Render.texts(preview).find(item =>
                /^\d+\.\d+\./.test(item.text) && item.text.trim().endsWith(" " + bank));
            return !!heading;
        }, 15000, "The Report layout exposes the navigable bank heading for " + bank);
        return heading;
    }

    function showTypeTable(preview, bank, probe, beam) {
        const heading = bankHeading(preview, bank);
        preview.contentY = heading.mapToItem(preview.contentItem, 0, 0).y;
        let slot;
        tryVerify(() => {
            slot = Render.descendants(heading.parent).find(item =>
                /^report\.experiments\./.test(item.objectName) && item.modelData?.id === "experiment_type");
            return !!slot;
        }, 15000, "Report publishes Experiment type for the requested measured bank " + bank);
        preview.contentY = slot.mapToItem(preview.contentItem, 0, 0).y;
        tryVerify(() => {
            const names = Render.texts(slot).filter(item => Ui.rendered(item))
                .map(item => item.text.replace(/[\s\u2060]+/g, " ").trim().toLowerCase());
            return names.includes("powder") &&
                names.some(text => typeof probe === "string" ? text === probe : probe.test(text)) &&
                names.some(text => beam.test(text));
        }, 5000, "The actual visible table describes the authored powder experiment for " + bank);
        return heading;
    }

    function checkDataExcluded(preview) {
        const data = (preview.model.contents ?? []).find(category => category.key === "data");
        verify(data && !data.included, "The Report's Contents explicitly excludes measured Data");
        verify(!(preview.model.experiments ?? []).some(record =>
                   record.categories.some(category => category.id === "data")),
               "The preview prepares no published measured-data category while Contents excludes it");
        verify(!Render.descendants(preview).some(item => item.modelData?.id === "data"),
               "An excluded measured-data category does not create even an offscreen table or slot");
    }

    function dataCategory(record) {
        return record?.categories.find(category => category.id === "data" &&
            (category.table.row_count ?? category.table.rows.length) > 0);
    }

    function experimentType(record) {
        return record?.categories.find(category => category.id === "experiment_type" && category.rows.length > 0);
    }

    function scrollToBank(preview, name) {
        const heading = bankHeading(preview, name);
        const offset = heading.mapToItem(preview.contentItem, 0, 0).y;
        preview.contentY = offset;
        verify(Math.abs(preview.contentY - offset) < 1,
               "The actual Report viewport jumps to the heading of " + name);
    }

    // Review 11 F3: a completed, currently visible Report refreshes in place.
    function test_data_refresh_publishes_the_current_bank_first_data() {
        return [{tag: "stay-on-last", jump: false}, {tag: "jump-while-refreshing", jump: true}];
    }

    function test_data_refresh_publishes_the_current_bank_first(data) {
        const names = ["high_angle", "low_angle", "ninety_degree", "sxrd"];
        Ui.click(test, Probe, app, "appBar.tab.report");
        const report = Session.project.report;
        let preview;
        tryVerify(() => (preview = Ui.control(Probe, app, "report.preview")) !== null, 15000,
                  "The real Report preview opens for the four measured tutorial banks");
        scrollToBank(preview, "high_angle");
        showTypeTable(preview, "high_angle", "neutron", /^time[- ]of[- ]flight$/);
        tryVerify(() => report.complete && names.every(name => experimentType(
            preview.model.experiments.find(record => record.id === name))), 30000,
                  "The initial generation publishes every bank after starting in an earlier bank");
        checkDataExcluded(preview);
        const oldTypes = {};
        for (const record of preview.model.experiments)
            oldTypes[record.id] = JSON.stringify(experimentType(record));

        Ui.expandGroup(test, Probe, app, "group.reportContents");
        scrollToBank(preview, "sxrd");
        let box;
        tryVerify(() => (box = Ui.control(Probe, app, "report.contents.data")) && box.enabled &&
                  !box.checked, 5000, "The real Data checkbox is initially unchecked while the last bank is in view");
        const firstPublications = [];
        const observed = new Set();
        const priority = data.jump ? "ninety_degree" : "sxrd";
        let jumped = false;
        const jump = () => {
            if (data.jump && !jumped) {
                jumped = true;
                scrollToBank(preview, priority);
            }
        };
        const observe = () => {
            if (report.hidden.includes("data"))
                return;
            const banks = report.model.experiments ?? [];
            const newData = banks.filter(record => dataCategory(record) && !observed.has(record.id));
            if (newData.length > 0) {
                const old = {};
                for (const record of banks.filter(record => !dataCategory(record)))
                    old[record.id] = JSON.stringify(experimentType(record));
                firstPublications.push({banks: newData.map(record => record.id), old});
                newData.forEach(record => observed.add(record.id));
            }
        };
        report.modelChanged.connect(observe);
        // The viewport move follows the user's checkbox action even if its first
        // new bank is already running. A completed unrelated bank must not overtake it.
        const requestJump = () => {
            if (!report.hidden.includes("data"))
                Qt.callLater(jump);
        };
        report.hiddenChanged.connect(requestJump);
        try {
            Ui.click(test, Probe, app, "report.contents.data");
            tryVerify(() => firstPublications.some(batch => batch.banks.includes(priority)), 30000,
                      "The requested visible bank publishes its newly included measured Data");
            if (data.jump)
                verify(jumped, "The real viewport changes while the Data refresh is being requested");
            const state = firstPublications.find(batch => batch.banks.includes(priority));
            if (data.jump) {
                const redirected = firstPublications.find(batch => batch.banks.some(name => name !== "sxrd"));
                compare(redirected.banks.filter(name => name !== "sxrd"), [priority],
                        "After the viewport jump the new target gets priority over earlier offscreen banks");
            } else {
                compare(firstPublications[0].banks, [priority],
                        "The last visible bank publishes before any earlier bank from the preceding generation");
            }
            compare(state.banks, [priority], "The visible bank gets a separate early publication");
            for (const name of names.filter(name => name !== priority && (!data.jump || name !== "sxrd")))
                compare(state.old[name], oldTypes[name],
                        "While the visible bank updates, its offscreen peer retains the earlier Experiment type: " + name);

            const heading = bankHeading(preview, priority);
            let slot;
            tryVerify(() => (slot = Render.descendants(heading.parent).find(item => item.modelData?.id === "data")),
                      15000, "The in-place update installs the actual Data slot for the requested bank");
            preview.contentY = slot.mapToItem(preview.contentItem, 0, 0).y;
            // These counts come from the measured loops in the committed tutorial ZIP.
            const expectedPoints = priority === "sxrd" ? "147500" : "9951";
            tryVerify(() => {
                if (!slot.item || !Ui.rendered(slot.item))
                    return false;
                const text = Render.texts(slot.item).filter(Ui.rendered).map(item =>
                    item.text.replace(/[,\s\u2060]+/g, ""));
                return text.some(token => /\bData$/.test(token) || /\.Data$/.test(token)) &&
                    text.includes("Points") && text.includes(expectedPoints);
            }, 15000, "The requested bank paints the Data heading and the authored point count in the real preview");
            tryVerify(() => names.every(name => dataCategory(
                report.model.experiments.find(record => record.id === name))), 30000,
                      "The remaining banks eventually publish their measured data too");
        } finally {
            report.modelChanged.disconnect(observe);
            report.hiddenChanged.disconnect(requestJump);
        }
    }

    function test_wide_stack_keeps_clearance_at_both_extremes() {
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        const page = Ui.page(app).item;
        const tab = Array.from(page.mainTabs).find(item => item.text === "Stacked");
        verify(tab && tab.enabled, "The real four-pattern experiment offers the Stacked view");
        Ui.click(test, Probe, app, tab.objectName);
        const chart = Render.descendants(page).find(item => item.objectName === "scanView.stacked" && item.shown);
        verify(chart, "The selected Stacked chart is shown on the Experiment page");
        Session.project.patternXAxis = "d_spacing";
        Session.project.stackedSpacing = "wide";
        Preferences.patternYScale = "linear";
        tryCompare(chart.scan, "dShown", true, 15000, "The chart uses the owner's d-spacing axis");
        tryCompare(chart.scan, "loaded", 4, 15000, "Every measured bank loads before inspecting the traces");
        const layer = findChild(chart, "scanView.stacked.layer");
        verify(layer, "The Stacked chart exposes the trace layer for its drawn plot area");
        tryCompare(layer, "drawnDatasetCount", 4, 15000, "The actual plot draws all four measured traces");
        verify(waitForRendering(chart), "Trace bounds are observed after rendering the selected chart");
        const rows = Array.from({length: 4}, (_, index) => layer.rowOf(index));
        const peaks = Array.from({length: 4}, (_, index) => layer.peakOf(index));
        verify(rows.every(Number.isFinite) && peaks.every(Number.isFinite) && layer.height > 0,
               "All drawn trace baselines and peaks have finite coordinates inside a real plot");
        const pixelSpan = (layer.yMax - layer.yMin) / layer.height;
        verify(Math.min(...rows) - layer.yMin >= pixelSpan,
               "The lowest baseline has space for its stroke above the plot's bottom edge");
        verify(layer.yMax - Math.max(...peaks) >= pixelSpan,
               "The tallest displayed peak has space for its stroke below the plot's top edge");
    }
}
