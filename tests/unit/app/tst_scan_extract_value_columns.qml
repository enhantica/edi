// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "ScanExtractedValueColumns"
    when: windowShown
    property var app
    readonly property string stem: "warm_detector_long_calibration_exposure_with_sample_and_monitor_"
    readonly property var expected: ["52.3450 K", "0.125"]

    Component {
        id: application
        Main { visible: true }
    }
    FontMetrics { id: metrics }

    function cleanup() {
        Session.closeProject();
        if (app)
            app.destroy();
        app = null;
    }

    function openScan() {
        const fixture = Probe.repoUrl("tests/fixtures/correlations/scan-sequential");
        const location = SettingsProof.copyProject(fixture);
        const analysis = "analysis/analysis.edi";
        const rules = [
            "loop_",
            "_sequential_fit_extract.id",
            "_sequential_fit_extract.target",
            "_sequential_fit_extract.pattern",
            "_sequential_fit_extract.required",
            'Temperature diffrn.ambient_temperature "^# TEMP ([0-9.]+)" false',
            'Field diffrn.ambient_field "^# FIELD ([0-9.]+)" false'
        ].join("\n");
        verify(SettingsProof.write(location, analysis, SettingsProof.text(location, analysis) + "\n" + rules + "\n"),
               "The scratch scan declares two independently authored extract rules");
        for (const [index, original] of ["01", "02"].entries()) {
            const folder = "experiments/scan/";
            const source = folder + original + ".xy";
            const pattern = SettingsProof.text(location, source);
            verify(pattern.length > 0 && SettingsProof.write(location, folder + stem + index + ".xy",
                "# TEMP 52.3450\n# FIELD 0.125\n" + pattern) && SettingsProof.remove(location, source),
                "Each long-named scan file carries both authored extract values");
        }
        verify(Session.openProject(location), "The private scan opens through the desktop loader: " + Session.lastError);
        tryVerify(() => app.pagesWanted > 0 && app.pagesBuilt === app.pagesWanted, 10000,
                  "The real workflow pages are built before opening Datasets");
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        Ui.waitForWorkflowPage(test, app);
        Ui.click(test, Probe, app, "sideBar.tab.basic");
    }

    function actualInk(item, row) {
        const view = app.contentItem;
        const origin = row.mapToItem(view, 0, 0);
        const opacity = item.opacity;
        const before = settledFrame(item);
        const scale = before.width / view.width;
        const scaleY = before.height / view.height;
        metrics.font = item.font;
        const centre = item.mapToItem(view, item.width / 2, 0).x;
        const radius = metrics.advanceWidth(item.text) / 2 + 3;
        const left = Math.max(0, Math.floor((centre - radius) * scale));
        const right = Math.min(before.width, Math.ceil((centre + radius) * scale));
        const top = Math.max(0, Math.floor(origin.y * scaleY));
        const bottom = Math.min(before.height, Math.ceil((origin.y + row.height) * scaleY));
        let without;
        try {
            item.opacity = 0;
            without = settledFrame(item);
        } finally {
            item.opacity = opacity;
        }
        let first = right, last = -1;
        for (let x = left; x < right; ++x) {
            for (let y = top; y < bottom; ++y) {
                const shown = before.pixel(x, y), reference = without.pixel(x, y);
                if (Math.abs(shown.r - reference.r) + Math.abs(shown.g - reference.g)
                    + Math.abs(shown.b - reference.b) > 0.035) {
                    first = Math.min(first, x);
                    last = Math.max(last, x);
                }
            }
        }
        return last < 0 ? [] : [first / scale - origin.x, last / scale - origin.x];
    }

    function settledFrame(item) {
        const view = app.contentItem;
        let previous, result;
        tryVerify(() => {
            app.update();
            if (!waitForRendering(view, 150))
                return false;
            result = grabImage(view);
            const origin = item.mapToItem(view, 0, 0);
            const sx = result.width / view.width, sy = result.height / view.height;
            const sample = [Math.round(origin.x * sx), Math.round(origin.y * sy)];
            for (let x = 1; x < item.width; x += 3)
                for (let y = 1; y < item.height; y += 3)
                    sample.push(String(result.pixel(Math.floor((origin.x + x) * sx),
                                                    Math.floor((origin.y + y) * sy))));
            const crop = sample.join();
            const stable = crop === previous;
            previous = crop;
            return stable;
        }, 3000, "The composed value stays at rest across two frames");
        return result;
    }

    function test_numbers_keep_their_full_spelling_and_gap_data() {
        return [1400, 820, 580].map(width => ({ tag: String(width), width }));
    }

    function test_numbers_keep_their_full_spelling_and_gap(data) {
        app = application.createObject(null);
        verify(app !== null, "The original Main window opens for this table-width test");
        openScan();
        app.width = data.width;
        app.height = 960;
        tryVerify(() => app.width === data.width && app.height === 960 && !Ui.moving(app.contentItem), 3000,
                  "The actual window holds the requested width and settled layout: " + data.width);
        Ui.expandGroup(test, Probe, app, "group.datasets");
        const table = Ui.find(Ui.page(app), "datasets.list", true);
        verify(table !== null, "The Datasets group owns the real table at " + data.width);
        let row, labels;
        tryVerify(() => {
            row = table.itemAtIndex(0);
            if (!row || !row.extracted || JSON.stringify(row.extracted) !== JSON.stringify(expected))
                return false;
            labels = Render.descendants(row).filter(item => typeof item.shownNumber === "string");
            return labels.length === 2;
        }, 4000, "Both full authored numbers reach the displayed row's model at " + data.width);
        Ui.scrollIntoView(row);
        const name = findChild(row, "datasets.name.0");
        verify(name && Ui.exposed(row), "The long file's row and Name column are visible at " + data.width);
        app.update();
        verify(waitForRendering(row), "Datasets draws the settled row at " + data.width);
        mouseMove(app.contentItem, 8, 24);
        const ink = labels.map(label => actualInk(label, row));
        const issues = [];
        let cramped = false;
        for (const [index, label] of labels.entries()) {
            metrics.font = label.font;
            const room = label.width - label.leftPadding - label.rightPadding;
            const whole = metrics.advanceWidth(expected[index]);
            cramped = cramped || room < whole - 0.5;
            const [left, right] = ink[index];
            const cell = label.mapToItem(row, 0, 0, label.width, label.height);
            if (label.text !== expected[index] || room < whole - 0.5
                || label.font.pixelSize !== Style.Sizes.fontPixelSize || label.truncated
                || !ink[index].length || left < cell.x - 0.5 || right > cell.x + cell.width + 0.5
                || right - left < metrics.tightBoundingRect(expected[index]).width - 3)
                issues.push(expected[index] + " drawn as " + label.text + " in " + room + " px (needs " + whole +
                            " px), font " + label.font.pixelSize + ", ink " + ink[index]);
        }
        if (ink[0].length && ink[1].length && ink[0][1] + 1 >= ink[1][0])
            issues.push("The two drawn values touch or overlap: " + JSON.stringify(ink));
        const drawnName = Render.texts(name).find(label => label.text.includes(stem.slice(0, 6)));
        verify(drawnName && Ui.rendered(drawnName), "The narrowed Name still draws identifiable file text");
        metrics.font = drawnName.font;
        if (cramped && drawnName.width >= metrics.advanceWidth(stem + "0"))
            issues.push("The long Name still takes room before both numeric columns are protected");
        compare(issues.join("\n"), "", "At " + data.width + " px the full ordinary-size numbers have separate ink and the long Name yields first");
    }
}
