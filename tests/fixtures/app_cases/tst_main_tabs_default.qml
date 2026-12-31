// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "../../unit/app/ExampleProjects.js" as FixedExamples
import QtTest
import "../../unit/app/MeasuredLoad.js" as MeasuredLoad

import edi.app

// Each page opens on its own main-view tab and shows another only after the user clicks that tab on that page (owner,
// 2026-12-02): a tab clicked on one page or in an earlier project never moves a page, and a data load that
// makes a tab available does not switch to it.
TestCase {
    id: test
    name: "MainTabsDefault"
    when: windowShown

    property var window: null
    readonly property url lbco: FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt")
    readonly property url cif: Qt.resolvedUrl("../../../app/tutorials/files/lbco.cif")
    readonly property url measuredData: Qt.resolvedUrl("../../../app/tutorials/files/hrpt.xye")

    // A page's main-view tab button ("pattern", "measCalc", ...), under that page only: every page has its own copy.
    function tab(page, key) {
        const main = findChild(window, `workflow.${page}.mainContent`);
        return main ? findChild(main, `mainArea.tab.${key}`) : null;
    }
    function show(page, enumValue) {
        AppState.open(enumValue);
        const key = page === "structure" ? "structure" : "pattern";
        tryVerify(() => tab(page, key)?.checked && AppState.mainView?.pageKey === page && AppState.mainView?.displayedKey === key, 20000, page + " opens on " + key);
    }
    function click(page, key) {
        const button = tab(page, key);
        verify(button && button.enabled, key + " on " + page + " can be clicked");
        button.click();
        tryVerify(() => button.checked, 3000);
    }

    function initTestCase() {
        failOnWarning(/qml|QML|\.js:/);
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        verify(window);
        window.width = 1440;
        window.height = 900;
        window.visible = true;
        verify(Session.openProject(lbco), Session.lastError);
    }
    function cleanupTestCase() {
        Session.closeProject();
        window.destroy();
    }

    // The user's clicks in one project: each moves only its own page.
    function test_a_a_click_moves_only_its_page() {
        show("structure", AppState.Page.Structure);
        verify(tab("structure", "structure").checked, "Structure opens on its Structure view");
        click("structure", "pattern");
        show("experiment", AppState.Page.Experiment);
        verify(tab("experiment", "pattern").checked, "Experiment is not moved by a click on Structure");
        click("experiment", "measCalc");
        show("structure", AppState.Page.Structure);
        verify(tab("structure", "structure").checked, "Structure returns to its default view");
        show("experiment", AppState.Page.Experiment);
        verify(tab("experiment", "pattern").checked, "Experiment returns to its default view");
    }

    // A new project: every page back on its default view, and a data load enabling a tab does not switch to it.
    function test_b_a_new_project_and_its_data_keep_the_default_views() {
        verify(Session.createProject("tabs", ""), Session.lastError);
        show("structure", AppState.Page.Structure);
        verify(tab("structure", "structure").checked, "Structure opens on its Structure view in the new project");
        verify(Session.project.loadStructure(cif), Session.lastError);

        show("experiment", AppState.Page.Experiment);
        verify(tab("experiment", "pattern").checked, "Experiment opens on Pattern in the new project");
        verify(Session.project.createExperiment());
        MeasuredLoad.run(test, window, Session.project, () =>
            verify(Session.project.loadData(0, measuredData), Session.lastError));
        tryVerify(() => tab("experiment", "measCalc").enabled, 10000, "the data makes Meas vs calc available");
        wait(500);
        verify(tab("experiment", "pattern").checked, "Experiment stays on Pattern after the data loads");

        show("structure", AppState.Page.Structure);
        verify(tab("structure", "structure").checked, "Structure is still on its Structure view after the data load");
    }

    // How far each drawn frame is off the selected tab's page.
    property var offsets: []
    Connections {
        target: test.window
        function onFrameSwapped() {
            const view = AppState.mainView;
            if (view?.pagesView)
                test.offsets.push(view.pagesView.itemAt(view.tabIndex).x - view.pagesView.contentItem.contentX);
        }
    }

    // A window made narrow and wide again keeps the visible main pane on its selected tab.
    function test_c_a_resize_keeps_the_page() {
        show("experiment", AppState.Page.Experiment);
        click("experiment", "measCalc");
        wait(600);
        for (const width of [360, 1440, 700, 1440]) {
            offsets = [];
            window.width = width;
            wait(400);
            const sidebar = findChild(window, "workflow.experiment.sidebarHost");
            tryCompare(sidebar, "visible", width >= AppSizes.switchWidth, 2000,
                       "The selected main pane fills narrow windows and keeps the separate wide sidebar");
            verify(offsets.length > 0, "frames were drawn at " + width);
            verify(offsets.every(offset => Math.abs(offset) <= 1), "off the page at " + width + ": " + offsets.map(Math.round));
        }
    }

    // A click on a tab slides to its page.
    function test_d_a_click_slides() {
        show("structure", AppState.Page.Structure);
        show("experiment", AppState.Page.Experiment);
        wait(600);
        offsets = [];
        click("experiment", "measCalc");
        wait(600);
        verify(offsets.filter(offset => Math.abs(offset) > 1).length > 1, "the click slides: " + offsets.map(Math.round));
        verify(Math.abs(offsets[offsets.length - 1]) <= 1, "and ends on the page");
    }
}
