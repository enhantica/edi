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
    }

    function test_both_sides_at_the_switch_and_only_one_below() {
        start(1280);
        const boundary = Math.ceil(AppSizes.sideBarBelowWidth);
        verify(boundary > 800 && boundary < 1200, "The captured desktop switch is between the approved narrow scene and the ordinary desktop");
        panes(true, true);
        buttons("sidebar");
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
        tryCompare(assistant, "enabled", true, 4000, "The production desktop assistant can be opened on this project");
        press(assistantButton);
        tryVerify(() => app.assistantPanel && app.assistantPanel.opened && app.assistantPanel.visible &&
                        !shown(pane("mainContent")), 4000,
                  "Opening the assistant reveals its real right-side pane in the narrow window");
        buttons("assistant");
        press(assistantButton);
        tryVerify(() => !app.assistantPanel.opened, 4000, "Clicking the active robot closes the actual assistant pane");
        panes(!row.fromSide, row.fromSide);
        buttons(row.fromSide ? "sidebar" : "main");
    }

    function test_sidebar_scroll_place_survives_a_switch() {
        start(360, 640);
        panes(true, false);
        buttons("main");
        press(sidebarButton);
        panes(false, true);
        Ui.expandGroup(test, Probe, app, "group.atom_site");
        const group = Ui.find(Ui.page(app), "group.atom_site", true);
        verify(group, "The real Atom sites group is available as a scroll landmark");
        let viewport = group.parent;
        while (viewport && !(typeof viewport.contentY === "number" && viewport.contentHeight > viewport.height + 8))
            viewport = viewport.parent;
        verify(viewport, "The low narrow sidebar has enough content to move away from its start");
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
        verify(SettingsProof.type(editor, "7."), "Real input types an unfinished decimal without accepting it");
        compare(editor.text, "7.", "The unfinished value is present before switching");
        press(sidebarButton);
        panes(true, false);
        compare(value.item.value, 3.88, "Switching panes cannot commit the unfinished value");
        press(sidebarButton);
        panes(false, true);
        compare(Ui.find(Ui.page(app), "group.cell", true), group, "The same Cell group is retained");
        compare(group.collapsed, false, "The open Cell group is still open");
        if (!popup.visible)
            press("cell.length_a");
        tryCompare(popup, "visible", true, 2000, "The same value editor is usable on return");
        compare(Ui.parameterValue(test, value, popup).text, "7.", "The unfinished text survives the switch");
        compare(value.item.value, 3.88, "The saved parameter remains unedited after returning");
    }
}
