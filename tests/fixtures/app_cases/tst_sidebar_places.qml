// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle

import edi.app
import edi.app.test

// Every sidebar tab of real projects, each group open in turn (edi ADR-0017 §3): the folded groups are a line exactly
// where the heights drawn say that they do not fit, a table shows all its rows or takes the free height, and it is the
// same whether the project was opened before the page was or after it.
TestCase {
    id: test

    name: "SidebarPlaces"
    when: windowShown

    property var window: null
    readonly property real title: EaStyle.Sizes.tabBarHeight
    readonly property var pages: ["Project", "Structure", "Experiment", "Analysis", "Report"]

    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        verify(window);
        window.width = 1400;
        window.height = 900;
        window.visible = true;
        Preferences.autoCollapse = true;
        Preferences.pinnedGroups = "";
    }
    function cleanupTestCase() {
        Session.closeProject();
        window.destroy();
    }
    function init() {
        failOnWarning(/SideBar\w*\.qml.*(TypeError|ReferenceError|Binding loop)|DataTable\.qml.*(TypeError|ReferenceError|Binding loop)/);
    }
    function openProject(name) {
        verify(Session.openProject(Qt.resolvedUrl(`../../../docs/user/cli/${name}/project`)), Session.lastError);
    }
    // On the current item of every SwipeView around it.
    function onScreen(item): bool {
        const chain = [];
        for (let up = item; up !== null; up = up.parent) {
            if (up.currentItem !== undefined && up.contentChildren !== undefined && !chain.includes(up.currentItem))
                return false;
            chain.push(up);
        }
        return item.visible;
    }
    // The sidebar column the page shows with its groups, or null (a text, or nothing to show yet).
    function shownColumn(item = window.contentItem): var {
        if (item.arrange !== undefined && item.openGroup !== undefined)
            return item.groups.length > 0 && onScreen(item) ? item : null;
        for (const child of item.children) {
            const found = shownColumn(child);
            if (found !== null)
                return found;
        }
        return null;
    }
    function round(value): real {
        return Math.round(value * 10) / 10;
    }
    // What is drawn: each group's name, place and height, and its shown tables' heights.
    function look(column): var {
        return column.groups.map(group => {
            const at = group.mapToItem(column, 0, 0);
            return [group.objectName, round(at.x), round(at.y), round(group.height)].concat(group.collapsed ? [] : group.tables.filter(table => table.visible).map(table => round(table.height)));
        });
    }
    function check(column, what) {
        const open = column.openGroup, above = [], below = [];
        let all = 0, passed = false, cut = false;
        for (const group of column.groups) {
            passed = passed || group === open;
            all += group.height;
            if (group.collapsible && group.collapsed) {
                compare(group.height, title, `${what}: ${group.objectName} is a title high`);
                (passed ? below : above).push(group);
                continue;
            }
            fuzzyCompare(group.height, group.openHeight, 0.1, `${what}: ${group.objectName} shows all its content`);
            for (const table of group.tables) {
                if (!table.visible || table.count === 0)
                    continue;
                const rows = table.fullHeight;
                verify(rows >= table.headerItem.height + table.count * table.tableRowHeight - 0.1);
                all += rows - table.height;
                cut = cut || rows > table.height + 0.1;
            }
        }
        const height = column.height + 0.5, line = groups => title * Math.max(0, groups.length - 1);
        const lineBelow = open !== null && below.length > 1 && all > height;
        const lineAbove = open !== null && above.length > 1 && all - (lineBelow ? line(below) : 0) > height;
        compare(column.below.length, lineBelow ? below.length : 0, `${what}: the line below, ${round(all)} px of content in ${column.height}`);
        compare(column.above.length, lineAbove ? above.length : 0, `${what}: the line above, ${round(all)} px of content in ${column.height}`);
        const drawn = column.contentHeight;
        if (cut)
            verify(Math.abs(drawn - column.height) < 0.6 || drawn > column.height, `${what}: a table is cut and ${round(column.height - drawn)} px are free`);
        fuzzyCompare(drawn, column.groups.reduce((sum, group) => sum + group.height, 0) - (lineAbove ? line(above) : 0) - (lineBelow ? line(below) : 0), 0.1, `${what}: nothing else takes room`);
        // Asked again from the start, it stays the same.
        const now = JSON.stringify(look(column));
        column.arrange(false);
        compare(JSON.stringify(look(column)), now, `${what}: asked again`);
    }
    // Its content is made, in the background while the page is, and its tables are drawn.
    function ready(group): bool {
        return Array.from(group.contentItem.children).every(child => child.status !== Loader.Loading) && group.tables.every(table => !table.visible || table.drawn);
    }
    // Every group of every tab of a page open in turn: what is drawn, by page, tab and group.
    function visit(page, seen, what, known = {}) {
        AppState.open(AppState.Page[page]);
        wait(200);
        for (const name of ["basic", "extras", "info", "tools", "settings"]) {
            let tab = null;
            // A project opened on the page makes the page anew.
            const find = () => findChild(findChild(window, `workflow.${page.toLowerCase()}.sidebarHost`), `sideBar.tab.${name}`);
            tryVerify(() => (tab = find()) !== null && (name !== "basic" || tab.enabled), 10000, `${page} has its ${name} tab`);
            if (!tab.enabled)
                continue;
            tab.checked = true;
            wait(150);
            // A page's Main tab always has groups, the others where the block has something for them. They come after the
            // page, all that were there before.
            const wanted = Object.keys(known).filter(key => key.startsWith(`${page} ${name} `)).length;
            let column = shownColumn();
            if (name === "basic" || wanted > 0)
                tryVerify(() => (column = shownColumn()) !== null && column.height > title && column.groups.filter(group => group.collapsible).length >= wanted, 20000, `${page} shows the groups of ${name}`);
            if (column === null)
                continue;
            for (let count = -1; count !== column.groups.length; wait(200))
                count = column.groups.length;
            for (const group of column.groups.slice()) {
                // As a graphics card draws a group: the layer puts a picture of it beside it in the column.
                group.layer.enabled = true;
                if (!group.collapsible)
                    continue;
                if (group.collapsed)
                    group.titleArea.clicked();
                else
                    column.arrangeLater();
                // Rows and texts arrive after the group has opened: until nothing has changed for a while.
                let last = "", same = 0;
                for (let tries = 0; tries < 200 && same < 4; ++tries) {
                    wait(25);
                    const now = JSON.stringify(look(column));
                    same = now === last && ready(group) ? same + 1 : 0;
                    last = now;
                }
                compare(same, 4, `${group.title} comes to rest`);
                const at = `${what}, ${page}, ${name}, ${group.title}`;
                check(column, at);
                seen[`${page} ${name} ${group.objectName}`] = last;
            }
        }
    }
    function test_lines_and_tables_data(): var {
        return ["pd-neut-cwl_lbco-hrpt", "pd-neut-tof_ferrite-austenite-beer_joint", "pd-neut-cwl_ho2banio5-d1b"].map(name => ({
                    "tag": name
                }));
    }
    function test_lines_and_tables(data) {
        const before = {}, after = {};
        // The project first, then each page.
        Session.closeProject();
        AppState.open(AppState.Page.Project);
        openProject(data.tag);
        for (const page of pages)
            visit(page, before, "project first");
        verify(Object.keys(before).length > 20);
        // Each page first, then the project on it.
        for (const page of pages) {
            openProject(data.tag);
            AppState.open(AppState.Page[page]);
            wait(300);
            openProject(data.tag);
            visit(page, after, "page first", before);
        }
        for (const key of Object.keys(before))
            compare(after[key], before[key], key);
    }
    // A fit changes numbers, and with them no line and no table's height.
    function test_after_a_fit_it_looks_the_same() {
        const before = {}, after = {};
        AppState.open(AppState.Page.Experiment);
        // A copy: a fit writes its results beside the project.
        const copy = TestFiles.copyFolder(Qt.resolvedUrl("../../../docs/user/cli/pd-xray-cwl_ceo2-round-robin_sample/project"));
        verify(Session.openProject(TestFiles.url(copy)), Session.lastError);
        visit("Experiment", before, "before the fit");
        const fit = Session.project.fit;
        fit.start();
        tryVerify(() => fit.running, 20000, "the fit starts");
        tryVerify(() => !fit.running, 120000, "the fit ends");
        wait(300);
        visit("Experiment", after, "after the fit", before);
        for (const key of Object.keys(before))
            compare(after[key], before[key], key);
    }
}
