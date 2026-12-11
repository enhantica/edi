// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// The last group a sidebar tab shows draws no line under it, collapsed or open, and every group above it does: the
// line only separates groups (the owner, 2026-12-11). Checked on every page and tab, in a project whose Analysis
// Settings hides its scan-only groups and in a scan that shows them.
TestCase {
    id: test
    name: "SidebarLastGroup"
    when: windowShown

    property var window: null
    readonly property var pages: [["project", AppState.Page.Project], ["structure", AppState.Page.Structure], ["experiment", AppState.Page.Experiment], ["analysis", AppState.Page.Analysis], ["report", AppState.Page.Report]]
    readonly property var tabs: ["basic", "extras", "info", "tools", "settings"]

    function initTestCase() {
        failOnWarning(/qml|QML|\.js:/);
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        verify(window);
        window.width = 1440;
        window.height = 900;
        window.visible = true;
    }
    function cleanupTestCase() {
        Session.closeProject();
        window.destroy();
    }

    // The groups under an item, by the column holding them; a group's own contents are not searched.
    function columns(item, found) {
        for (const child of item.children) {
            if (child.collapsible !== undefined) {
                const list = found.get(child.parent) ?? [];
                list.push(child);
                found.set(child.parent, list);
            } else {
                columns(child, found);
            }
        }
        return found;
    }

    // In each column, the lowest group shown is the last one and no other is.
    function checkTab(page, key) {
        const sidebar = findChild(window, `workflow.${page}.manualSidebar`);
        verify(sidebar, page + " has a sidebar");
        const button = findChild(sidebar, `sideBar.tab.${key}`);
        if (!button || !button.enabled)
            return 0;
        button.click();
        tryVerify(() => button.checked, 3000, `${page} ${key} opens`);
        const content = findChild(sidebar, `sideBar.content.${key}`);
        if (!content || !content.item)
            return 0;
        wait(50);
        let checked = 0;
        for (const groups of columns(content.item, new Map()).values()) {
            const shown = groups.filter(group => group.visible && group.listed !== false);
            if (shown.length === 0)
                continue;
            const lowest = shown.reduce((low, group) => group.y > low.y ? group : low);
            for (const group of shown) {
                compare(group.last, group === lowest, `${page} ${key}: "${group.title}" ${group === lowest ? "is the last group, no line" : "has a group below it, a line"}`);
                ++checked;
            }
            // Open and folded alike.
            lowest.collapsed = !lowest.collapsed;
            wait(20);
            verify(lowest.last, `${page} ${key}: "${lowest.title}" stays last when ${lowest.collapsed ? "folded" : "open"}`);
            lowest.collapsed = !lowest.collapsed;
        }
        return checked;
    }

    function checkProject(url) {
        verify(Session.openProject(url), Session.lastError);
        tryVerify(() => Session.project && !Session.project.calculating, 60000);
        let checked = 0;
        for (const [page, value] of pages) {
            AppState.open(value);
            tryVerify(() => findChild(window, `workflow.${page}.manualSidebar`)?.visible, 20000, page + " shows");
            for (const key of tabs)
                checked += checkTab(page, key);
        }
        verify(checked > 10, `${checked} groups checked`);
    }

    function test_a_hidden_scan_groups() {
        checkProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_lbco-hrpt/project"));
        AppState.open(AppState.Page.Analysis);
        const sidebar = findChild(window, "workflow.analysis.manualSidebar");
        findChild(sidebar, "sideBar.tab.settings").click();
        const shown = findChild(sidebar, "group.shownParameters");
        verify(shown && shown.visible, "Analysis Settings shows Parameters shown");
        verify(shown.last, "Parameters shown is last: the scan-only groups after it are hidden");
    }
    function test_b_scan_groups_shown() {
        checkProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_cosio-d20_scan-213f/project"));
        AppState.open(AppState.Page.Analysis);
        const sidebar = findChild(window, "workflow.analysis.manualSidebar");
        findChild(sidebar, "sideBar.tab.settings").click();
        const shown = findChild(sidebar, "group.shownParameters");
        verify(shown && shown.visible && !shown.last, "in a scan, Parameters shown has groups below it");
    }
}
