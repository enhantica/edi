// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/RenderedTable.js" as Render
import "../../unit/app/UiInteraction.js" as Ui

Item {
    Component {
        id: appFactory
        Main {
            visible: true
            width: 1280
            height: 800
        }
    }
    TestCase {
        id: test
        name: "SidebarDefaults"
        when: windowShown
        property var app: null
        property int sidebarTabCount: 0
        function cleanup() {
            Session.closeProject();
            if (app) {
                app.close();
                app.destroy();
            }
            app = null;
        }
        function page(name) {
            Ui.click(test, Probe, app, "appBar.tab." + name);
            tryVerify(() => Math.abs(Ui.page(app).mapToItem(app.contentItem, 0, 0).x) < 1, 2000, "The selected page reaches the actual viewport before sidebar inventory");
        }
        function tab(name) {
            const button = Ui.control(Probe, app, name);
            verify(button !== null && button.enabled, "The sidebar inventory revisits an actual enabled tab");
            if (!button.checked)
                Ui.click(test, Probe, app, name);
            tryCompare(button, "checked", true, 2000, "The requested sidebar tab is selected before first-group inventory");
            tryVerify(() => !Ui.moving(app.contentItem), 2000, "The selected sidebar tab settles before group observations");
            verify(waitForPolish(app), "The selected sidebar tab completes its actual group layout");
            const views = Render.descendants(Ui.page(app)).filter(item => item.interactive === false && item.count === sidebarTabCount && item.currentItem && item.currentItem.sourceComponent !== undefined && item.contentItem && item.contentItem.currentItem === item.currentItem);
            compare(views.length, 1, "The first-group inventory locates one real sidebar view rather than an empty match");
            const index = button.TabBar.index;
            verify(index >= 0 && index < sidebarTabCount, "The inventory tab has its actual toolkit position among every sidebar tab");
            tryCompare(views[0], "currentIndex", index, 2000, "The first-group inventory reads the requested sidebar tab");
            tryVerify(() => Math.abs(views[0].currentItem.mapToItem(views[0], 0, 0).x) < 0.1, 2000, "The selected sidebar pane reaches its viewport before first-group observations");
        }
        function groups() {
            const groups = Render.descendants(Ui.page(app)).filter(item => typeof item.collapsed === "boolean" && item.titleArea && Ui.inPane(item.titleArea));
            return groups.sort((a, b) => a.titleArea.mapToItem(app.contentItem, 0, 0).y - b.titleArea.mapToItem(app.contentItem, 0, 0).y);
        }
        function clickHeader(group) {
            Ui.scrollIntoView(group.titleArea);
            const point = Ui.clickPoint(group.titleArea);
            verify(point !== null, "The real first group's title is exposed for a user fold");
            mouseClick(group.titleArea, point.x, point.y);
        }
        function test_every_tab_data() {
            return ["home", "project", "structure", "experiment", "analysis", "report"].map(name => ({
                        tag: name,
                        page: name
                    }));
        }
        function test_every_tab(data) {
            Preferences.resetToDefaults();
            const location = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/scan_template/project"));
            verify(Session.openProject(location), "Fresh sidebar acceptance opens a private nonempty saved project");
            app = appFactory.createObject(null);
            verify(app !== null, "Sidebar defaults are observed in the actual application");
            app.requestActivate();
            tryCompare(app, "active", true, 2000, "Real sidebar folding reaches the active application window");
            page(data.page);
            if (data.page !== "home")
                tryVerify(() => Render.descendants(Ui.page(app)).some(item => String(item.objectName).startsWith("sideBar.tab.")), 5000, "The selected workflow page loads its actual sidebar before inventory");
            const allTabs = Render.descendants(Ui.page(app)).filter(item => String(item.objectName).startsWith("sideBar.tab."));
            sidebarTabCount = allTabs.length;
            const tabs = allTabs.filter(item => Ui.rendered(item) && item.enabled);
            if (data.page === "home") {
                compare(tabs.length, 0, "Home has no sidebar tab or foldable first group to default");
                return;
            }
            verify(tabs.length > 0, "Every workflow page exposes its actual enabled sidebar tabs");
            const order = ["basic", "extras", "info", "text", "tools", "settings"];
            const shownTabs = tabs.sort((a, b) => a.TabBar.index - b.TabBar.index);
            const keys = shownTabs.map(button => button.objectName.split(".").pop());
            const failures = [];
            if (JSON.stringify(keys) !== JSON.stringify(order.filter(key => keys.includes(key))))
                failures.push("Sidebar tabs must follow Main, Extra, Info, Text, Tools, Settings");
            const inventory = {
                structure: ["space_group_symop", "expanded_atom_site", "space_group_symop_magn_operation", "space_group_symop_magn_centering", "expanded_atom_site_moment", "space_group_magn_symbols"],
                experiment: ["data", "refln", "data_source", "data_calc", "pd_calc"],
                analysis: ["fit_parameter", "fit_result", "experiment_fit_result", "structure_fit_result"],
                report: ["report_file"]
            };
            const outputIds = inventory[data.page] ?? [];
            const seen = {};
            const remembered = [];
            for (const button of shownTabs) {
                tab(button.objectName);
                const paneGroups = groups();
                const key = button.objectName.split(".").pop();
                seen[key] = paneGroups.map(group => group.categoryId ?? group.objectName);
                for (const [index, group] of paneGroups.entries()) {
                    if (group.collapsible && group.collapsed !== (key !== "basic" || index !== 0))
                        failures.push(key + "/" + group.title + " has the wrong fresh fold");
                }
                const first = paneGroups[0];
                if (first?.collapsible)
                    remembered.push({
                        tab: button.objectName,
                        name: first.objectName,
                        title: first.title
                    });
            }
            if (data.page === "experiment" && !(seen.info ?? []).includes("data"))
                failures.push("The measured project's Measured data belongs in Info");
            for (const key of ["basic", "extras"]) {
                for (const id of seen[key] ?? []) {
                    if (outputIds.includes(id))
                        failures.push(key + " still contains output-only " + id);
                }
            }
            for (const entry of remembered) {
                tab(entry.tab);
                let first = groups()[0];
                verify(first && first.objectName === entry.name && first.title === entry.title, "The remembered-state witness targets the same actual first group");
                const userFold = !first.collapsed;
                entry.userFold = userFold;
                clickHeader(first);
                tryCompare(first, "collapsed", userFold, 1500, "Actual pointer input changes the first group's fold");
                page("home");
                page(data.page);
                tab(entry.tab);
                first = groups()[0];
                verify(first && first.objectName === entry.name && first.title === entry.title, "Returning to the tab restores the same first group");
                compare(first.collapsed, userFold, "An explicit user fold or unfold wins over the fresh default");
            }
            Session.closeProject();
            verify(Session.openProject(location), "Reopening the saved fixture starts a new project session");
            page(data.page);
            for (const entry of remembered) {
                tab(entry.tab);
                const first = groups()[0];
                verify(first && first.objectName === entry.name && first.title === entry.title, "Reopening restores the same first group for the default check");
                const main = entry.tab === "sideBar.tab.basic";
                // The shared Project page keeps Main as the user left it (owner, 2026-12-11).
                const collapsed = data.page === "project" && main ? entry.userFold : !main;
                if (first.collapsed !== collapsed)
                    failures.push(entry.tab + "/" + entry.title + " does not follow its fold rule after reopening");
            }
            compare(failures.join("\n"), "", data.page + " follows the sidebar placement and folding rules");
        }
    }
}
