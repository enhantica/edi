// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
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
        compare(title.text.replace(/\u00a0/g, " "), expectedTitle, "The first frame names the actual tutorial project");
        for (const expected of [expectedAuthors, expectedSummary])
            verify(Render.texts(top).some(item => Ui.rendered(item) && item.text.replace(/\u00a0/g, " ") === expected),
                   "Packet item 3: the first frame paints the authored metadata: " + expected);
        verify(Render.texts(top).some(item => Ui.rendered(item) && /Project summary$/.test(item.text)),
               "The summary heading is already visible in the first frame");
        compare((top.model.experiments ?? []).length, 0,
                "Review 8 F5: the first populated header arrives before the experiment tables");
        console.info("HEXAFERRITE_REPORT_FIRST_FRAME_MS " + (Date.now() - opening));
        const patternName = /^report\.pattern\.\d+$/;
        const patterns = () => Render.descendants(top).filter(item => patternName.test(item.objectName));
        compare(patterns().length, 0, "Opening at the title leaves offscreen pattern charts unbuilt");
        let heading;
        tryVerify(() => {
            heading = Render.texts(top).find(item => /\bhigh_angle\b/.test(item.text)
                && /^\d+\.\d+\./.test(item.text));
            return heading !== undefined;
        }, 5000, "The report contains the heading of a real measured bank");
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
