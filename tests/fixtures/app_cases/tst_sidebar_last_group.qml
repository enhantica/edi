// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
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

    // The groups under an item, by the column holding them; a group's own contents are not searched. A Flickable or a
    // control holds its content under its contentItem, which its children do not list.
    function columns(item, found, seen) {
        seen = seen ?? new Set();
        if (!item || seen.has(item))
            return found;
        seen.add(item);
        const children = Array.from(item.children ?? []);
        if (item.contentItem)
            children.push(item.contentItem);
        for (const child of children) {
            if (child.collapsible !== undefined) {
                if (seen.has(child))
                    continue;
                seen.add(child);
                const list = found.get(child.parent) ?? [];
                list.push(child);
                found.set(child.parent, list);
            } else {
                columns(child, found, seen);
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
        if (!content)
            return 0;
        // A tab's content loads in the background once the tab is first shown.
        tryVerify(() => content.status === Loader.Ready && content.item !== null, 20000, `${page} ${key} loads`);
        wait(200);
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
        checkProject(FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt"));
        AppState.open(AppState.Page.Analysis);
        const sidebar = findChild(window, "workflow.analysis.manualSidebar");
        findChild(sidebar, "sideBar.tab.settings").click();
        const shown = findChild(sidebar, "group.shownParameters");
        verify(shown && shown.visible, "Analysis Settings shows Parameters shown");
        verify(shown.last, "Parameters shown is last: the scan-only groups after it are hidden");
    }
    function test_b_scan_groups_shown() {
        checkProject(FixedExamples.fixtureSource("pd-neut-cwl_cosio-d20_scan-213f"));
        AppState.open(AppState.Page.Analysis);
        const sidebar = findChild(window, "workflow.analysis.manualSidebar");
        findChild(sidebar, "sideBar.tab.settings").click();
        const shown = findChild(sidebar, "group.shownParameters");
        verify(shown && shown.visible && !shown.last, "in a scan, Parameters shown has groups below it");
    }
}
