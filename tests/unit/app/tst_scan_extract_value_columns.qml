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
    readonly property var extracted: ["52.3450 K", "0.125"]
    // Drawn with all its digits, without the zeros at its end: a value without an s.u. has none (ADR-0017).
    readonly property var expected: ["52.345 K", "0.125"]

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
        showSidebar();
        Ui.click(test, Probe, app, "sideBar.tab.basic");
    }

    // A narrow window shows the main view or the sidebar (ADR-0103): the button of the app bar brings the sidebar.
    function showSidebar() {
        tryVerify(() => AppSizes.appWidth === app.width && !AppState.sideMoving && !Ui.moving(app.contentItem), 3000,
                  "The pages have the width of the window and stand");
        if (!AppState.sideShown)
            Ui.click(test, Probe, app, "appBar.button.sideBar");
        tryVerify(() => !AppState.sideMoving && Ui.exposed(Ui.control(Probe, app, "sideBar.tab.basic")), 3000,
                  "The sidebar stands in the window");
    }

    function actualInk(item, row, spelling = item.text, leftAligned = false) {
        const view = app.contentItem;
        const origin = row.mapToItem(view, 0, 0);
        const opacity = item.opacity;
        const before = settledFrame(item);
        const scale = before.width / view.width;
        const scaleY = before.height / view.height;
        metrics.font = item.font;
        const advance = metrics.advanceWidth(spelling);
        const inset = leftAligned ? item.leftPadding : (item.width - advance) / 2;
        const start = item.mapToItem(view, inset, 0).x;
        const left = Math.max(0, Math.floor((start - 3) * scale));
        const right = Math.min(before.width, Math.ceil((start + advance + 3) * scale));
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
        return last < 0 ? [] : [first / scale - origin.x, (last + 1) / scale - origin.x];
    }

    function settledFrame(item) {
        const view = app.contentItem;
        let previous, result;
        tryVerify(Ui.kept(() => {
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
        }), 3000, "The composed value stays at rest across two frames");
        return result;
    }

    function assertRoomForNameAndValues(table, row, name, labels, authored) {
        const cells = Render.cells(row);
        verify(cells.length === 8 && cells[3] === name, "The scan row owns the expected Name and fixed controls");
        metrics.font = name.font;
        const gap = Math.ceil(Style.Sizes.fontPixelSize * 2 / 3);
        // ADR-0103 T10: budget ten authored characters plus the middle ellipsis.
        const leastText = Math.min(...Array.from({length: 9}, (_, i) =>
            metrics.advanceWidth(authored.slice(0, i + 1) + "…" + authored.slice(i - 9))));
        const nameRoom = Math.max(leastText, metrics.advanceWidth("Name"));
        const fileRoom = Math.max(metrics.advanceWidth("Data file"), metrics.advanceWidth(".xy") +
            Style.Sizes.smallIconPixelSize + 1.25 * Style.Sizes.fontPixelSize);
        const fixed = [0, 1, 2, 5].reduce((sum, index) => sum + cells[index].width, 0);
        const values = labels.reduce((sum, label, index) => {
            metrics.font = label.font;
            return sum + Math.ceil(metrics.advanceWidth(expected[index])) + label.leftPadding + label.rightPadding;
        }, 0);
        // Number, colour, Fitted, Name, file, Start and one repeated-values column yield six gaps.
        // The extra gap and its two insets are inside the repeated-values column.
        const required = fixed + nameRoom + name.leftPadding + name.rightPadding + fileRoom +
            4 * AppSizes.tableCellMargin + 2 * table.rowPadding + 7 * gap + values;
        verify(table.width >= required, "The authored Name and full numbers fit with the fixed cells, margins and gaps: " +
               table.width + " px available, " + required.toFixed(1) + " px required");
        verify(name.width - name.leftPadding - name.rightPadding >= nameRoom - 0.5,
               "The visible Name retains the independently measured minimum even when the numbers fit");
    }

    function assertDrawnName(name, row, authored) {
        compare(name.value, authored, "The visible Name belongs to the independently authored scan file");
        const label = name.cut ? Render.texts(name).find(item => item !== name && item.elide === Text.ElideMiddle) : name;
        verify(label && Ui.rendered(label), "An exposed label draws the scan Name");
        metrics.font = label.font;
        const room = label.width - label.leftPadding - label.rightPadding;
        const shown = name.cut ? metrics.elidedText(authored, Text.ElideMiddle, room) : authored;
        if (shown !== authored) {
            const ends = shown.split("…");
            verify(ends.length === 2 && ends[0] && ends[1] && ends[0].length + ends[1].length >= 10 &&
                   authored.startsWith(ends[0]) && authored.endsWith(ends[1]),
                   "The middle-elided Name keeps ten authored characters and both ends: " + shown);
        }
        const ink = actualInk(label, row, shown, true), box = name.mapToItem(row, 0, 0, name.width, name.height);
        metrics.font = label.font;
        verify(ink.length && ink[1] - ink[0] >= metrics.tightBoundingRect(shown).width - 3 &&
               ink[0] >= box.x - 0.5 && ink[1] <= box.x + box.width + 0.5,
               "The composed row draws the whole visible spelling of the Name inside its column: " + shown);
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
        showSidebar();
        Ui.expandGroup(test, Probe, app, "group.datasets");
        let table = null;
        tryVerify(() => (table = Ui.find(Ui.page(app), "datasets.list", true)) !== null, 2000, "The Datasets group owns the real table at " + data.width);
        let row, labels;
        tryVerify(() => {
            row = table.itemAtIndex(0);
            if (!row || !row.extracted || JSON.stringify(row.extracted) !== JSON.stringify(extracted))
                return false;
            labels = Render.descendants(row).filter(item => typeof item.shownNumber === "string");
            return labels.length === 2;
        }, 4000, "Both full authored numbers reach the displayed row's model at " + data.width);
        Ui.scrollIntoView(row);
        const name = findChild(row, "datasets.name.0");
        verify(name && Ui.exposed(row), "The long file's row and Name column are visible at " + data.width);
        mouseMove(app.contentItem, 8, 24);
        const settledRow = () => [name, ...labels].every(item => {
            for (let ancestor = item; ancestor; ancestor = ancestor.parent) {
                if (ancestor.opacity < .99 || ancestor.moving === true || ancestor.folding === true
                    || ancestor.underway === true || isPolishScheduled(ancestor))
                    return false;
            }
            // A partially revealed cell can exist and paint before both of its edges reach the viewport.
            return Ui.visiblePointerPoint(app, item, {x: 1, y: 1}) !== null &&
                   Ui.visiblePointerPoint(app, item, {x: item.width - 1, y: item.height - 1}) !== null;
        });
        tryVerify(Ui.kept(() => {
            if (!settledRow())
                return false;
            app.update();
            return waitForRendering(row, 150) && settledRow();
        }), 5000, "The Name and both extracted cells are wholly exposed in the settled Datasets frame: " + data.width);
        const ink = labels.map(label => actualInk(label, row));
        const issues = [];
        const authored = stem + "0";
        assertRoomForNameAndValues(table, row, name, labels, authored);
        assertDrawnName(name, row, authored);
        for (const [index, label] of labels.entries()) {
            metrics.font = label.font;
            const room = label.width - label.leftPadding - label.rightPadding;
            const whole = metrics.advanceWidth(expected[index]);
            const [left, right] = ink[index];
            const cell = label.mapToItem(row, 0, 0, label.width, label.height);
            if (label.text !== expected[index] || room < whole - 0.5
                || label.font.pixelSize !== Style.Sizes.fontPixelSize || label.truncated
                || !ink[index].length || left < cell.x - 0.5 || right > cell.x + cell.width + 0.5
                || right - left < metrics.tightBoundingRect(expected[index]).width - 3)
                issues.push(expected[index] + " drawn as " + label.text + " in " + room + " px (needs " + whole +
                            " px), font " + label.font.pixelSize + ", ink " + ink[index]);
        }
        if (ink[0].length && ink[1].length && ink[0][1] >= ink[1][0])
            issues.push("The two drawn values touch or overlap: " + JSON.stringify(ink));
        compare(issues.join("\n"), "", "At " + data.width + " px the full ordinary-size numbers have separate ink and the long Name yields first");
    }
}
