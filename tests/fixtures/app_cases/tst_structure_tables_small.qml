// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// The tables of the Structure page in the narrowest window: what does not fit scrolls into view (edi ADR-0103).
TestCase {
    id: test

    name: "StructureTablesSmall"
    when: windowShown

    property var window: null

    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        window.width = 1440;
        window.height = 800;
        window.visible = true;
        verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_cosio-d20_2k/project")), Session.lastError);
        tryVerify(() => findChild(window, "appBar.tab.report").enabled, 30000);
        AppState.open(AppState.Page.Structure);
    }
    function named(name) {
        return findChild(window, name) ?? ItemLocator.findAnywhere(window, name);
    }
    function shown(item, name) {
        if (!item.visible || item.objectName === name)
            return item.visible ? item : null;
        for (const child of item.children) {
            const found = shown(child, name);
            if (found !== null)
                return found;
        }
        return null;
    }
    function cleanupTestCase() {
        Session.closeProject();
        window.destroy();
    }

    function test_the_last_column_comes_into_view_data() {
        return [
            {
                tag: "structures",
                tab: "basic",
                group: "group.structures",
                table: "structures.list",
                kept: "structures.name.0",
                last: "structures.remove.0"
            },
            {
                tag: "bond settings",
                tab: "extras",
                group: "group.geom",
                table: "geom.bondRules",
                kept: "geom.bondRules.element2.0",
                last: "geom.bondRules.reset.0"
            },
            {
                tag: "bonds",
                tab: "info",
                group: "group.geom_bond",
                table: "geom.bonds",
                kept: "geom.bonds.site1.0",
                last: "geom.bonds.distance.0"
            },
            {
                tag: "moments",
                tab: "basic",
                group: "group.atom_site_moment",
                table: "atomSiteMoments.list",
                kept: "atomSiteMoment.label.0",
                last: "atomSiteMoment.symmform.0"
            }
        ];
    }
    function test_the_last_column_comes_into_view(data) {
        Preferences.sideBarInstead = false;
        window.width = 1440;
        tryCompare(AppSizes, "appWidth", 1440);
        tryVerify(() => findChild(window, "workflow.structure.sidebarHost") !== null, 30000);
        const sidebar = findChild(window, "workflow.structure.sidebarHost");
        tryVerify(() => findChild(sidebar, "sideBar.tab." + data.tab) !== null, 30000);
        const tab = findChild(sidebar, "sideBar.tab." + data.tab);
        tryVerify(() => tab.mapToItem(null, tab.width, 0).x <= window.width && tab.visible);
        mouseClick(tab);
        tryCompare(tab, "checked", true);
        // The tab has slid into place. Info has a group of the same name.
        let group = null;
        tryVerify(() => {
            group = shown(sidebar, data.group);
            return group !== null && Math.abs(group.mapToItem(sidebar, 0, 0).x) < 1;
        }, 30000);
        if (group.collapsed)
            mouseClick(group.titleArea);
        tryCompare(group, "collapsed", false);
        tryVerify(() => named(data.table) !== null, 30000);
        const table = named(data.table);
        tryVerify(() => findChild(table, data.last) !== null, 10000);
        tryVerify(() => table.columnWidths.length > 0);
        tryCompare(table, "scrollsSideways", false);

        Preferences.sideBarInstead = true;
        window.width = 360;
        tryCompare(table, "scrollsSideways", true);
        const place = name => {
            const item = findChild(table, name);
            const left = item.mapToItem(table, 0, 0).x;
            return left >= -0.5 && left + item.width <= table.width + 0.5;
        };
        verify(!place(data.last));
        for (let press = 0; press < 12; ++press) {
            table.forceActiveFocus();
            keyClick(Qt.Key_Right);
        }
        tryVerify(() => place(data.last));
        verify(place(data.kept));
    }
}
