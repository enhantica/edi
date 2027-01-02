// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

TestCase {
    id: test
    name: "RecentProjectsHeight"
    when: windowShown
    property var app
    property var savedPaths
    readonly property int seededCount: 80
    Component {
        id: application
        Main {}
    }
    function init() {
        savedPaths = RecentProjects.settings.recent.slice();
        RecentProjects.settings.recent = Array.from({
            length: seededCount
        }, (_, i) => "/missing/onboarding/project-" + i);
        RecentProjects.refresh();
        app = application.createObject(null);
        verify(app !== null, "Recent projects acceptance opens the production window");
        AppState.open(AppState.Page.Project);
    }
    function cleanup() {
        if (app)
            app.destroy();
        app = null;
        RecentProjects.settings.recent = savedPaths;
        RecentProjects.refresh();
    }
    function test_status_header_is_empty() {
        Ui.expandGroup(test, Probe, app, "group.recentProjects");
        const table = Ui.control(Probe, app, "recentProjects.list");
        verify(table !== null && waitForPolish(table), "The real Recent projects table completes layout");
        const headers = Render.cells(table.headerItem);
        compare(headers.length, 4, "Recent projects retains its four table columns");
        compare(headers[2].text, "", "The status icon column has no header");
        // A live delegate can appear before its column position is laid out.
        const end = Date.now() + 5000;
        function iconLayout() {
            const status = Ui.control(Probe, app, "recentProjects.status.0");
            const remove = Ui.control(Probe, app, "recentProjects.remove.0");
            if (!status || !remove || !status.visible || !remove.visible ||
                status.width <= 0 || remove.width <= 0)
                return null;
            for (const icon of [status, remove]) {
                for (let item = icon; item && item !== table; item = item.parent)
                    if (test.isPolishScheduled(item))
                        return null;
            }
            return {status, remove, statusX: status.mapToItem(table, 0, 0).x,
                    removeX: remove.mapToItem(table, 0, 0).x};
        }
        let drawn = null;
        tryVerify(Ui.kept(() => {
            const before = iconLayout();
            const remaining = end - Date.now();
            if (!before || remaining <= 0 || isPolishScheduled(table))
                return false;
            app.update();
            if (!waitForRendering(table, Math.min(100, remaining)))
                return false;
            drawn = iconLayout();
            return drawn && !isPolishScheduled(table) &&
                   drawn.status === before.status && drawn.remove === before.remove &&
                   Math.abs(drawn.statusX - before.statusX) <= 0.5 &&
                   Math.abs(drawn.removeX - before.removeX) <= 0.5;
        }), 5000, "Recent projects draws its status and remove controls at their settled column positions");
        const status = drawn.status;
        verify(drawn.statusX < drawn.removeX, "The status icon precedes the remove control");
        verify(status.toolTip.length > 0, "The headerless status remains explained by its tooltip");
    }
    function test_recent_table_grows_when_sidebar_grows() {
        app.width = 1450;
        app.height = 650;
        let sidebar, main, point;
        tryVerify(() => {
            sidebar = findChild(Ui.page(app), "workflow.project.manualSidebar");
            main = sidebar && findChild(sidebar, "sideBar.tab.basic");
            point = Ui.clickPoint(main);
            return point !== null && main.enabled;
        }, 5000, "The active Project sidebar exposes Main at the smaller window size");
        mouseClick(main, point.x, point.y);
        tryCompare(main, "checked", true, 2000, "Pointer input selects the active Project sidebar Main tab");
        Ui.expandGroup(test, Probe, app, "group.recentProjects");
        const group = findChild(sidebar, "group.recentProjects");
        verify(group !== null, "Recent projects belongs to the active Project sidebar");
        const table = findChild(group, "recentProjects.list");
        verify(table !== null, "The resize check reaches the actual Recent projects table");
        tryCompare(table, "count", seededCount, 2000, "The settings-backed table loads every seeded project");
        tryVerify(() => table.roomColumn && table.roomColumn.height > 0 && table.roomShown > 2,
                  3000, "The populated table lays out more than two rows in its live sidebar viewport");
        function contained() {
            const bottom = table.mapToItem(app.contentItem, 0, table.height).y;
            return bottom <= app.contentItem.height;
        }
        // The group still moves to its place while its table is filled, for about 0.4 s.
        tryVerify(contained, 1000, "Recent projects remains within the smaller visible application");
        const small = {viewport: table.roomColumn.height, rows: table.roomShown, height: table.height};
        for (let expansion = 0; expansion < 2; ++expansion) {
            app.height = 950;
            tryVerify(() => table.roomColumn.height > small.viewport, 3000,
                      "The live sidebar viewport grows before measuring its Recent projects table");
            tryVerify(() => table.roomShown > small.rows && table.height > small.height, 4000,
                      "Recent projects displays more rows after the actual sidebar grows");
            verify(waitForRendering(app.contentItem) && contained(),
                   "The expanded Recent projects remains within the rendered application");
            if (expansion === 0) {
                app.height = 650;
                tryCompare(table.roomColumn, "height", small.viewport, 3000, "The active sidebar returns to its original viewport height");
                tryCompare(table, "roomShown", small.rows, 4000, "The table gives back the rows from its first expansion");
                tryCompare(table, "height", small.height, 4000, "The table returns to its original rendered height");
            }
        }
    }
}
