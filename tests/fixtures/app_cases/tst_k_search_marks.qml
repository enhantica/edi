// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest

import edi.app

TestCase {
    id: test
    name: "KSearchMarks"
    when: windowShown

    property var window: null
    readonly property url crystalProject: FixedExamples.fixtureSource("pd-neut-cwl_cosio-d20")
    readonly property url magneticProject: FixedExamples.fixtureSource("pd-neut-cwl_cosio-d20_2k")
    readonly property url crystalStructure: ExampleRoots.fixedUrl("pd-neut-cwl_lbco-hrpt/project/structures/lbco.edi")

    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null, {
            width: 1440,
            height: 900,
            visible: true
        });
        verify(window);
    }

    function cleanup() {
        Session.closeProject();
    }

    function cleanupTestCase() {
        window.destroy();
    }

    function openTools(projectUrl) {
        verify(Session.openProject(projectUrl), Session.lastError);
        AppState.open(AppState.Page.Experiment);
        tryVerify(() => AppState.mainView?.pageKey === "experiment" && AppState.kChart?.shown, 20000);
        tryVerify(() => !Session.project.calculating);
        const sidebar = findChild(window, "workflow.experiment.manualSidebar");
        const tools = findChild(sidebar, "sideBar.tab.tools");
        verify(tools);
        tools.click();
        let group = null;
        tryVerify(() => {
            group = findChild(sidebar, "group.k_search");
            return group?.onScreen;
        });
        group.collapsed = false;
        return group;
    }

    function test_overlay_follows_marking_and_table_selection() {
        const group = openTools(crystalProject);
        const project = Session.project;
        const chart = AppState.kChart;
        const layer = findChild(chart, "chart.peaks");
        const table = findChild(group, "kSearch.list");
        const markButton = findChild(group, "kSearch.mark");
        verify(layer && table && markButton);
        markButton.click();
        tryCompare(chart, "peakMode", true);
        project.clearKMarks();
        project.toggleKMarkAt(30, 0);
        project.toggleKMarkAt(40, 0);
        tryCompare(table, "count", 2);
        const firstName = `chart.peak.${group.rows[0].index}`;
        const secondName = `chart.peak.${group.rows[1].index}`;
        const markVisible = name => ItemLocator.findUnder(layer, name)?.visible === true;
        tryVerify(() => markVisible(firstName) && markVisible(secondName));

        markButton.click();
        tryCompare(chart, "peakMode", false);
        tryCompare(layer, "visible", false);
        compare(table.count, 2);
        compare(table.currentIndex, -1);

        tryCompare(table, "drawn", true);
        const selectSecond = () => {
            tryVerify(() => ItemLocator.shown(table.itemAtIndex(1)));
            const row = table.itemAtIndex(1);
            mousePress(row);
            tryCompare(table, "currentIndex", 1);
            mouseRelease(row);
            tryVerify(() => markVisible(secondName));
        };
        selectSecond();
        verify(!markVisible(firstName));

        const main = findChild(window, "workflow.experiment.mainContent");
        findChild(main, "mainArea.tab.measCalc").click();
        tryCompare(AppState.mainView, "displayedKey", "meascalc");
        tryCompare(layer, "visible", false);
        findChild(main, "mainArea.tab.pattern").click();
        tryVerify(() => markVisible(secondName));

        table.forceActiveFocus();
        keyClick(Qt.Key_Escape);
        tryCompare(table, "currentIndex", -1);
        tryCompare(layer, "visible", false);
        selectSecond();
        mouseClick(table.headerItem);
        tryCompare(layer, "visible", false);
        selectSecond();
        group.collapsed = true;
        tryCompare(layer, "visible", false);
        group.collapsed = false;
        compare(table.currentIndex, -1);
        selectSecond();
        const sidebar = findChild(window, "workflow.experiment.manualSidebar");
        findChild(sidebar, "sideBar.tab.basic").click();
        tryCompare(layer, "visible", false);
        findChild(sidebar, "sideBar.tab.tools").click();
        tryCompare(group, "onScreen", true);
        compare(table.currentIndex, -1);
    }

    function test_link_hint_counts_enabled_crystal_structures() {
        openTools(magneticProject);
        const project = Session.project;
        const chart = AppState.kChart;
        const links = project.currentExperiment.linkedStructures;
        const linkHint = "Link and enable the crystal structure to search k for.";
        verify(project.structureAt(0).magnetic);
        project.setKSearchActive(true);
        tryCompare(chart, "peakNote", linkHint);
        project.setKSearchActive(false);

        verify(project.loadStructure(crystalStructure), project.lastError);
        const crystal = project.structureAt(1);
        verify(!crystal.magnetic);
        tryVerify(() => !project.calculating);
        project.setKSearchActive(true);
        tryCompare(chart, "peakNote", linkHint);
        project.setKSearchActive(false);

        links.append();
        tryCompare(links, "count", 2);
        tryVerify(() => !project.calculating);
        project.setKSearchActive(true);
        compare(project.kSearch.parent, 1);
        compare(chart.peakNote, "");
        project.setKSearchActive(false);

        verify(links.setEnabled(1, false));
        project.setKSearchActive(true);
        tryCompare(chart, "peakNote", linkHint);
        project.setKSearchActive(false);

        // A Le Bail phase still has a crystal lattice when its file has no atom sites.
        verify(links.setEnabled(1, true));
        verify(links.setEnabled(0, false));
        tryVerify(() => !project.calculating);
        const lattice = ["data_lbco", "_edi.schema_version 3", "_structure.calc_method le_bail", "_cell.length_a 3.88", "_cell.length_b 3.88", "_cell.length_c 3.88", "_cell.angle_alpha 90", "_cell.angle_beta 90", "_cell.angle_gamma 90", "_space_group.name_h_m 'P m -3 m'", "_space_group.coord_system_code 1", ""].join("\n");
        compare(project.applyText(crystal.text.file, lattice), "");
        compare(project.structureAt(1).atomSites.count, 0);
        tryVerify(() => !project.calculating);
        project.setKSearchActive(true);
        compare(project.kSearch.parent, 1);
        verify(chart.peakNote !== linkHint);
    }
}
