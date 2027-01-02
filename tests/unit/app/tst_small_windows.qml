// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

SmallWindowSession {
    id: test
    name: "SmallWindows"

    function init() {
        Preferences.resetToDefaults();
        Preferences.sideBarBeside = true;
        Preferences.sideBarInstead = false;
        Preferences.assistantShown = false;
    }

    function test_both_sides_at_the_switch_and_only_one_below() {
        start(1280, 800, "analysis");
        const boundary = Math.ceil(AppSizes.switchWidth);
        verify(boundary > 800 && boundary < 1200, "The captured desktop switch is between the approved narrow scene and the ordinary desktop");
        panes(true, true);
        buttons("sidebar");
        // The live Analysis tab strip supplies the width at the current font size.
        console.info("Rendered Analysis switch width:", boundary);
        resize(boundary);
        panes(true, true);
        buttons("sidebar");
        resize(boundary - 1);
        panes(true, false);
        buttons("main");
        press(sidebarButton);
        panes(false, true);
        buttons("sidebar");
        resize(boundary);
        panes(true, true);
        buttons("sidebar");
        press(sidebarButton);
        panes(true, false);
        buttons("main");
        resize(boundary - 1);
        panes(false, true);
        buttons("sidebar");
        press(sidebarButton);
        panes(true, false);
        resize(boundary);
        panes(true, false);
        buttons("main");
        press(sidebarButton);
        panes(true, true);
    }

    function test_assistant_temporarily_takes_the_right_side_data() {
        return [{tag: "from-main", fromSide: false}, {tag: "from-sidebar", fromSide: true}];
    }

    function test_assistant_temporarily_takes_the_right_side(row) {
        start();
        panes(true, false);
        if (row.fromSide)
            press(sidebarButton);
        panes(!row.fromSide, row.fromSide);
        const assistant = button(assistantButton);
        verify(ApplicationInfo.assistantAvailable, "The desktop runner supplies an installed assistant runtime");
        tryCompare(assistant, "enabled", true, 4000, "The production desktop assistant can be opened on this project");
        press(assistantButton);
        tryVerify(() => app.assistantPanelShown && Ui.exposed(app.assistantPanel.contentItem) &&
                        Math.abs(app.assistantPanel.width - Ui.page(app).width) <= 1 &&
                        !shown(pane("mainContent")), 4000,
                  "The opened assistant occupies the narrow page and covers the project sidebar");
        buttons("assistant");
        press(assistantButton);
        tryVerify(() => !app.assistantPanelShown && !Ui.exposed(app.assistantPanel.contentItem), 4000,
                  "Clicking the active robot closes the actual assistant pane");
        panes(!row.fromSide, row.fromSide);
        buttons(row.fromSide ? "sidebar" : "main");
    }

    function test_sidebar_scroll_place_survives_a_switch() {
        start(360, 640, "analysis");
        panes(true, false);
        buttons("main");
        press(sidebarButton);
        panes(false, true);
        Ui.expandGroup(test, Probe, app, "group.parameters");
        const group = Ui.find(Ui.page(app), "group.parameters", true);
        const viewport = Ui.find(Ui.page(app), "parameters.list", true);
        verify(group && viewport, "The real Analysis group exposes its parameter list");
        tryVerify(() => viewport.contentHeight - viewport.height > 8, 2000,
                  "The parameter list has enough rows to move away from its start");
        const origin = viewport.originY ?? 0;
        const place = origin + Math.min(37, viewport.contentHeight - viewport.height);
        viewport.contentY = place;
        tryCompare(viewport, "contentY", place, 2000, "The sidebar viewport starts at a nondefault position");
        press(sidebarButton);
        panes(true, false);
        press(sidebarButton);
        panes(false, true);
        compare(group.collapsed, false, "The same open group is there on return");
        tryVerify(() => Math.abs(viewport.contentY - place) <= 1, 2000,
                  "Switching panes preserves the actual nondefault sidebar scroll position");
    }

    function test_draft_survives_a_wide_to_narrow_resize_and_the_keyboard() {
        start(1080);
        tryVerify(() => shown(pane("sidebarHost")), 2500, "The draft begins on the visible wide sidebar");
        Ui.expandGroup(test, Probe, app, "group.cell");
        const value = Ui.control(Probe, app, "cell.length_a");
        press("cell.length_a");
        const popup = findChild(value, Ui.parameterPopupName(value));
        tryCompare(popup, "visible", true, 2000, "Opening the real field exposes its popup");
        const editor = Ui.parameterValue(test, value, popup);
        const initial = value.item.value;
        verify(SettingsProof.type(editor, "3.9"), "The real editor accepts a complete numeric draft");
        compare(editor.text, "3.9", "The draft is pending before the resize");
        verify(editor.activeFocus, "The original popup field has focus before crossing the width");

        resize(800);
        panes(true, false);
        compare(value.item.value, initial, "Narrowing must leave the complete draft unapplied");
        // The switch has no key of its own (ADR-0103, W7): Tab reaches the button that shows the sidebar again.
        const toggle = button(sidebarButton);
        tryCompare(popup, "visible", false, 2000, "The popup of the hidden field closes");
        for (let tabs = 0; tabs < 12 && !toggle.activeFocus; ++tabs)
            keyClick(Qt.Key_Tab);
        verify(toggle.activeFocus, "Tab reaches the sidebar button");
        keyClick(Qt.Key_Space);
        panes(false, true);
        tryCompare(popup, "visible", true, 2000, "The sidebar button restores the original numeric popup");
        tryCompare(editor, "activeFocus", true, 2000, "The sidebar button restores focus to the original numeric field");
        compare(editor.text, "3.9", "The exact draft comes back after the width crossed the switch");
        compare(value.item.value, initial, "Restoring the editor does not submit its draft");
    }

    function test_report_tab_has_a_pointer_target_at_the_minimum() {
        start(360, 600, "analysis");
        const report = button("appBar.tab.report"), sidebar = button(sidebarButton);
        tryCompare(report, "iconOnly", true, 2000, "The compact bar uses the Report icon without a caption");
        const right = report.mapToItem(app.contentItem, report.width, report.height / 2);
        const left = sidebar.mapToItem(app.contentItem, 0, sidebar.height / 2);
        verify(left.x > right.x, "The Report target ends before the sidebar button begins");
        press("appBar.tab.report");
        tryCompare(app.appBarCentralTabs, "currentIndex", AppState.Page.Report, 2000,
                   "A pointer on the Report icon opens Report at the supported minimum");
    }

    function test_draft_and_open_group_survive_a_switch() {
        start();
        panes(true, false);
        press(sidebarButton);
        panes(false, true);
        Ui.expandGroup(test, Probe, app, "group.cell");
        const group = Ui.find(Ui.page(app), "group.cell", true);
        verify(group, "The real Cell group remains addressable");
        let value;
        tryVerify(() => {
            value = Ui.find(Ui.page(app), "cell.length_a", true);
            return value && value.item;
        }, 2000, "The editable Cell group exposes its length a");
        compare(value.item.value, 3.88, "The saved project starts with the authored cell length");
        press("cell.length_a");
        let popup;
        tryVerify(() => {
            popup = findChild(value, Ui.parameterPopupName(value));
            return popup && popup.visible;
        }, 2000, "Opening the actual cell value by pointer gives access to its owned editor");
        const editor = Ui.parameterValue(test, value, popup);
        const draft = "7e-";
        verify(SettingsProof.type(editor, draft), "Real input types a value with an unfinished exponent");
        compare(editor.text, draft, "The incomplete exponent is present in the editor before switching");
        compare(value.item.value, 3.88, "The editor has not submitted the input before the pointer leaves it");
        press(sidebarButton);
        panes(true, false);
        compare(value.item.value, 3.88, "Leaving the incomplete exponent keeps the saved value intact");
        press(sidebarButton);
        panes(false, true);
        compare(Ui.find(Ui.page(app), "group.cell", true), group, "The same Cell group is retained");
        compare(group.collapsed, false, "The open Cell group is still open");
        if (!popup.visible)
            press("cell.length_a");
        tryCompare(popup, "visible", true, 2000, "The same value editor is usable on return");
        compare(value.item.value, 3.88, "The saved value is still intact on returning to the editor");
        compare(Ui.parameterValue(test, value, popup).text, draft, "The unfinished exponent remains available to complete after returning");
    }
}
