// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQuick.Window
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import EasyApplication.Gui.Style as Style
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "ScanLateValueWidth"
    when: windowShown
    property var app
    readonly property string shortValue: "52.3 K"
    readonly property string wideValue: "1234.567890123456 K"

    Component {
        id: application
        Main { width: 1400; height: 900; visible: true }
    }
    Component {
        id: emptyExtractWindow
        Window {
            width: 900
            height: 620
            visible: true
            DatasetsGroup {
                width: 624
                collapsed: false
                pageShown: false
                project: Session.project
            }
        }
    }
    Component {
        id: chat
        // The real composer sits beside the table so it can keep focus without covering the test viewport.
        AssistantComposer { assistant: Session.assistant; toggleControl: null; width: 350; x: 25; y: 80; z: 50 }
    }
    Component {
        id: singleLine
        Rectangle {
            width: 350
            height: 40
            x: 25
            y: 80
            z: 50
            color: Style.Colors.themeBackground
            readonly property alias firstFocusItem: field
            TextInput {
                id: field
                anchors.fill: parent
                verticalAlignment: TextInput.AlignVCenter
                color: Style.Colors.themeForeground
                text: "A single-line edit outside Datasets"
            }
        }
    }
    QtObject { id: firstRowReader }
    FontMetrics { id: metrics }

    function cleanup() {
        Session.closeProject();
        if (app)
            app.destroy();
        app = null;
    }

    function labelAt(table, index) {
        const row = table.itemAtIndex(index);
        return row && Render.descendants(row).find(item => typeof item.shownNumber === "string");
    }

    function openWithDelayedValues(readFirst) {
        const location = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/correlations/scan-sequential"));
        const analysis = "analysis/analysis.edi";
        const rule = "\nloop_\n_sequential_fit_extract.id\n_sequential_fit_extract.target\n_sequential_fit_extract.pattern\n" +
            '_sequential_fit_extract.required\nTemperature diffrn.ambient_temperature "^# TEMP ([0-9.]+)" false\n';
        verify(SettingsProof.write(location, analysis, SettingsProof.text(location, analysis) + rule),
               "The project has an authored Temperature extraction");
        const folder = "experiments/scan/";
        const pattern = SettingsProof.text(location, folder + "01.xy");
        verify(pattern.length > 0, "The released scan fixture supplies a real measured pattern");
        for (let i = 1; i <= 24; ++i) {
            const value = (i === 2 ? wideValue : shortValue).split(" ")[0];
            const metadata = readFirst || i === 2 ? "# TEMP " + value + "\n" : "";
            verify(SettingsProof.write(location, folder + String(i).padStart(2, "0") + ".xy", metadata + pattern),
                   "Each scan file has its authored metadata state: " + i);
        }
        verify(Session.openProject(location), "The desktop opens the private scan: " + Session.lastError);
        if (readFirst) {
            tryVerify(() => app.pagesWanted > 0 && app.pagesBuilt === app.pagesWanted, 10000,
                      "The real workflow pages are ready");
            Ui.click(test, Probe, app, "appBar.tab.experiment");
            Ui.waitForWorkflowPage(test, app);
            Ui.selectSidebarTab(test, Ui.page(app), "basic");
        }
        const group = Ui.find(app.contentItem, "group.datasets", true);
        verify(group, "The window contains the real Datasets group");
        // Hold list demand at the existing producer boundary. The first file reads normally, and enabling
        // the list below lets its real background reader publish the other files under the active gesture.
        group.pageShown = false;
        if (readFirst) {
            Ui.expandGroup(test, Probe, app, "group.datasets");
            Session.project.setExperimentListShown(firstRowReader, true);
            Session.project.watchExperimentRow(firstRowReader, 0, true);
        }
        const table = Ui.find(group, "datasets.list", true);
        verify(table, "The expanded group has the production Datasets table");
        tryVerify(() => labelAt(table, 0) && labelAt(table, 1) &&
                  (readFirst ? labelAt(table, 0).text === shortValue :
                   [0, 1].every(index => !(table.itemAtIndex(index).extracted ?? []).some(Boolean))) &&
                  !(table.itemAtIndex(1).extracted ?? []).includes(wideValue), 7000,
                  "The initial data is shown before the wider file, with both value cells empty on the first-read route");
        app.update();
        verify(waitForRendering(table), "The narrow numeric column is drawn before the wider value can arrive");
        return {group, table};
    }

    function test_wide_value_waits_for_the_table_only_data() {
        return [{tag: "first-read-drag"}, {tag: "drag-at-start"}, {tag: "chat-focused"}, {tag: "outside-input-focused"}];
    }

    function test_wide_value_waits_for_the_table_only(data) {
        const readFirst = data.tag !== "first-read-drag";
        app = (readFirst ? application : emptyExtractWindow).createObject(null);
        verify(app, "The desktop window opens");
        const {group, table} = openWithDelayedValues(readFirst);
        const view = app.contentItem;
        const bar = table.ScrollBar.vertical;
        let editor, point, pressed = false;
        if (data.tag.endsWith("-focused")) {
            const outside = data.tag === "outside-input-focused";
            const host = (outside ? singleLine : chat).createObject(view);
            verify(host && host.firstFocusItem, "An editable field outside Datasets is visibly available");
            editor = host.firstFocusItem;
            if (outside)
                verify(editor instanceof TextInput, "The focus control is a real single-line TextInput");
            Ui.clickDrawn(test, app, editor);
            tryVerify(() => editor.activeFocus && !editor.readOnly, 3000,
                      "The editable field outside Datasets has the keyboard before the wider value arrives");
        } else {
            const thumb = bar?.contentItem;
            verify(thumb && bar.visible, "The table has an exposed vertical scroll thumb");
            const at = Ui.pointerAfterFrame(test, app, thumb);
            point = thumb.mapToItem(view, at.x, at.y);
            verify(table.atXBeginning && table.atYBeginning, "The scrollbar drag begins with the view at its origin");
            mousePress(view, point.x, point.y, Qt.LeftButton, Qt.NoModifier, 0);
            pressed = true;
        }

        let observeFrame;
        try {
            if (pressed)
                tryVerify(() => bar.pressed && table.atYBeginning, 2000, "The real scrollbar drag is held at the start");
            const columnGeometry = () => {
                const value = labelAt(table, 0);
                return JSON.stringify([table.columnWidths, value.mapToItem(table, 0, 0).x, value.width]);
            };
            const before = columnGeometry();
            const first = labelAt(table, 0);
            metrics.font = first.font;
            verify(first.width - first.leftPadding - first.rightPadding < metrics.advanceWidth(wideValue),
                   "The authored late value genuinely needs more space than the first painted column provides");
            let changedFrame;
            if (pressed) {
                observeFrame = () => {
                    const drawn = columnGeometry();
                    if (drawn !== before)
                        changedFrame = drawn;
                };
                app.frameSwapped.connect(observeFrame);
            }
            group.pageShown = true;
            tryVerify(() => (table.itemAtIndex(1)?.extracted ?? []).includes(wideValue), 7000,
                      "The real scan reader publishes the late, independently authored temperature");

            if (pressed) {
                // Observe a held press across the table's one-second quiet-width callback.
                const arrived = Date.now();
                tryVerify(() => {
                    compare(changedFrame ?? columnGeometry(), before,
                            "The painted columns stay fixed from publication until the user lets go");
                    verify(bar.pressed && table.atYBeginning, "The scrollbar stays held at the starting edge");
                    return Date.now() - arrived >= 1250;
                }, 3000, "The columns hold while the delayed width calculation has a chance to run");
            }
        } finally {
            if (observeFrame)
                app.frameSwapped.disconnect(observeFrame);
            if (pressed)
                mouseRelease(view, point.x, point.y, Qt.LeftButton, Qt.NoModifier, 0);
            Session.project.watchExperimentRow(firstRowReader, 0, false);
            Session.project.setExperimentListShown(firstRowReader, false);
        }

        tryVerify(() => {
            const label = labelAt(table, 1);
            if (!label || !Ui.rendered(label) || label.text !== wideValue || label.truncated)
                return false;
            metrics.font = label.font;
            return label.font.pixelSize === Style.Sizes.fontPixelSize &&
                label.width - label.leftPadding - label.rightPadding >= metrics.advanceWidth(wideValue) - .5 &&
                Ui.visiblePointerPoint(app, label, {x: 1, y: 1}) !== null &&
                Ui.visiblePointerPoint(app, label, {x: label.width - 1, y: label.height - 1}) !== null;
        }, 7000, "The late value is whole in its ordinary font after the table itself is at rest");
        app.update();
        verify(waitForRendering(table) && Ui.exposed(labelAt(table, 1)), "The whole value reaches the visible table frame");
        if (editor)
            verify(editor.activeFocus, "The outside editor keeps the keyboard while the value becomes whole");
    }
}
