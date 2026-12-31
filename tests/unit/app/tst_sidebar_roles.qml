// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import ProjectTextAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

TestCase {
    id: test
    name: "SidebarRoles"
    when: windowShown

    ProjectTextProof {
        id: dictionary
    }
    Component {
        id: application
        Main {
            width: 1350
            height: 950
        }
    }

    function test_tabs_follow_their_roles() {
        const source = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/e04_t1/xray-project"));
        const bonded = SettingsProof.repoText("tests/fixtures/structure_features/cubic-bonded.edi");
        verify(bonded.startsWith("data_cosio"), "The authored coordination fixture has its original block header");
        verify(SettingsProof.write(source, "structures/structure.edi", bonded.replace(/^data_cosio/, "data_structure")), "The same project owns a bonded crystal so the Polyhedra switch is applicable");
        verify(Session.openProject(source), "The sidebar witness opens measured data and a bonded Crystal structure");
        const app = application.createObject(null);
        verify(app && waitForRendering(app.contentItem), "The actual workflow window renders before sidebar navigation");
        tryVerify(() => app.pagesWanted > 0 && app.pagesBuilt === app.pagesWanted, 15000, "All workflow pages finish loading");
        const tabs = ["basic", "extras", "info", "text", "tools", "settings"];
        // Custom editors here still write .edi data even though their groups have no dictionary category ID.
        const editors = {
            project: ["su_format"],
            structure: ["structures"],
            experiment: ["experiments"],
            analysis: ["parameters"],
            report: ["reportContents", "reportExport"]
        };
        const tools = {
            project: [],
            structure: ["magnetic_analysis"],
            experiment: ["background_estimate", "k_search"],
            analysis: [],
            report: []
        };
        const empty = {
            project: ["tools"],
            analysis: ["tools"],
            report: ["extras", "tools", "settings"]
        };
        const ranks = dictionary.categoryRanks();
        const failures = [];
        try {
            for (const name of Object.keys(tools)) {
                Ui.click(test, Probe, app, "appBar.tab." + name);
                if (name === "structure")
                    Ui.click(test, Probe, app, "mainArea.tab.structure");
                const page = Ui.page(app);
                const sidebar = findChild(page, "workflow." + name + ".manualSidebar");
                verify(sidebar, "The current workflow page has a real sidebar for " + name);
                compare(Array.from(sidebar.tabs).map(tab => tab.objectName), tabs.map(tab => "sideBar.tab." + tab), name + " exposes Main, Extra, Info, Text, Tools and Settings in the approved order");
                for (const role of ["basic", "extras", "tools", "settings"]) {
                    const pane = Ui.selectSidebarTab(test, page, role, sidebar);
                    if ((empty[name] ?? []).includes(role)) {
                        const invite = Ui.find(pane, "sideBar.note.invite");
                        verify(invite && /href=["']idea["']/.test(invite.text), name + " opens an invitation and feedback link on its " + role + " tab");
                        continue;
                    }
                    const groups = Ui.groupNames(pane);
                    if (role === "tools") {
                        for (const group of tools[name])
                            if (!groups.includes(group))
                                failures.push(name + " Tools is missing " + group);
                    } else if (role === "settings") {
                        for (const group of tools[name])
                            if (groups.includes(group))
                                failures.push(name + " Settings contains the tool " + group);
                        if (name === "structure") {
                            const controlName = "structure.toolbar.polyhedra";
                            const polyhedra = findChild(page, controlName);
                            verify(polyhedra && polyhedra.visible && polyhedra.enabled, "The bonded Structure toolbar exposes its Polyhedra switch");
                            verify(groups.includes("appearance"), "Structure Settings hosts Appearance");
                            const original = polyhedra.checked;
                            compare(groups.includes("polyhedra"), original, "Polyhedra settings initially follow the real toolbar switch");
                            const toggle = () => {
                                if (Ui.exposed(polyhedra)) {
                                    Ui.click(test, Probe, app, controlName);
                                } else {
                                    Ui.click(test, Probe, app, "structure.toolbar.more");
                                    const popup = findChild(page, "structure.toolbar.more.popup");
                                    tryCompare(popup, "opened", true, 1000, "More reveals the actual compact toolbar actions");
                                    const proxy = Ui.find(popup.contentItem, controlName + ".overflow");
                                    verify(proxy && proxy.enabled, "The Polyhedra toggle has a visible action in More");
                                    mouseClick(proxy, proxy.width / 2, proxy.height / 2);
                                    if (popup.visible) {
                                        keyClick(Qt.Key_Escape);
                                        tryCompare(popup, "visible", false, 1000, "Closing More exposes Structure Settings again");
                                    }
                                }
                            };
                            toggle();
                            tryVerify(() => polyhedra.checked !== original && Ui.groupNames(pane).includes("polyhedra") === polyhedra.checked, 2000, "Turning the actual toolbar switch reveals or hides Polyhedra only in Settings");
                            toggle();
                            tryVerify(() => polyhedra.checked === original && Ui.groupNames(pane).includes("polyhedra") === original, 2000, "Returning the toolbar switch restores the original Settings groups");
                        }
                    } else {
                        if (name === "report" && role === "basic")
                            compare(groups, ["reportContents", "reportExport"], "Report Main places Export after Contents");
                        // Project Main also owns the entry points for starting or opening work.
                        const projectEntry = name === "project" && role === "basic" ? ["getStarted", "examples", "recentProjects"] : [];
                        if (projectEntry.length)
                            compare(groups.filter(group => projectEntry.includes(group)), projectEntry, "Project Main retains Project, Examples and Recent projects in their approved order");
                        for (const group of groups)
                            if (tools[name].includes(group) || (!Object.prototype.hasOwnProperty.call(ranks, group) && !editors[name].includes(group) && !projectEntry.includes(group)))
                                failures.push(name + " " + role + " contains a group without an .edi category: " + group);
                        if (name === "structure" && role === "basic" && Render.descendants(pane).some(item => item.objectName === "spaceGroup.magneticAnalysis" && Ui.inPane(item)))
                            failures.push("Structure Main still offers a magnetic analysis button");
                    }
                }
            }
            compare(failures, [], "Every workflow sidebar puts its .edi editors, tools and view settings in their assigned tabs");
        } finally {
            app.close();
            app.destroy();
            Session.closeProject();
        }
    }
}
