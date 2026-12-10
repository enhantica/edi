// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "MagneticMomentsDefault"
    when: windowShown
    property var app

    Component {
        id: application
        Main {}
    }

    function initTestCase() {
        RunLog.dismissCrash();
        AppState.reset();
        app = application.createObject(null, {
            width: 1400,
            height: 1000,
            visible: true
        });
        verify(app && waitForRendering(app.contentItem), "The magnetic gate uses the rendered production app");
    }

    function cleanup() {
        for (const dialog of Probe.objectsWithProperty(app, "opened"))
            if (dialog.opened && typeof dialog.close === "function")
                dialog.close();
        Session.closeProject();
    }

    function cleanupTestCase() {
        if (app)
            app.destroy();
    }

    function openAnalysis() {
        const input = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/magnetic_type_iv/gui/find-k-gamma"));
        verify(Session.openProject(input), "The app opens the measured Pnma cobalt project");
        tryVerify(() => app.pagesWanted > 0 && app.pagesBuilt === app.pagesWanted, 10000, "The project has built its workflow pages");
        tryCompare(Session.project, "calculating", false, 15000, "The measured source has finished calculating");
        Ui.click(test, Probe, app, "appBar.tab.structure");
        Ui.selectSidebarTab(test, Ui.page(app), "tools");
        Ui.expandGroup(test, Probe, app, "group.magnetic_analysis");
        Ui.click(test, Probe, app, "spaceGroup.magneticAnalysis");
        let popup = null;
        tryVerify(() => {
            popup = Probe.objectsNamed(app, "structures.magneticPopup").find(dialog => dialog.opened);
            return popup !== undefined;
        }, 5000, "The production analysis popup opens from the Structure sidebar");
        tryVerify(() => popup.nodes.length > 1 && !popup.busy, 15000, "Pnma offers multiple magnetic candidates at Gamma");
        return popup;
    }

    function press(item) {
        verify(item && item.visible && item.enabled, "The magnetic control is visible and enabled");
        const target = Ui.target(item);
        const point = Ui.clickPoint(target);
        verify(point, "The magnetic control is inside the visible dialog");
        mouseClick(target, point.x, point.y);
    }

    function test_modes_offer_the_same_groups_as_moments() {
        const popup = openAnalysis();
        const parameters = findChild(popup, "magnetic.parameters");
        verify(parameters && parameters.visible, "The dialog offers the Parameters selector before Start");
        compare(parameters.displayText, "parameters: Moments", "Moments must be selected on opening the dialog");
        const start = findChild(popup, "magnetic.startMoments");
        const isotropy = findChild(popup, "magnetic.isotropy");
        compare(start.model, ["Non-zero", "Zero"], "Moments offers only the physical start choices");
        verify(!isotropy.visible, "Moments hides the isotropy filter");

        press(findChild(popup, "magnetic.listView"));
        const table = findChild(popup, "magnetic.list");
        verify(table, "The magnetic group list is accessible in Moments");
        tryVerify(() => table.sourceModel.length > 1, 2000, "The list offers more than one magnetic group");
        const candidates = table.sourceModel.map(i => [popup.nodes[i].bns, popup.nodes[i].embedding]);
        verify(table.sites.indexOf("Co1") >= 0 && !table.irrepsShown, "The Moments list shows the cobalt site instead of irreps");

        parameters.activated(1);
        tryVerify(() => !popup.busy && isotropy.visible && table.irrepsShown, 15000, "Choosing Symmetry modes enables its irrep view and isotropy filter");
        compare(table.sourceModel.map(i => [popup.nodes[i].bns, popup.nodes[i].embedding]), candidates, "Both choices offer the same groups and embeddings with the default filters");
    }

    function test_default_add_never_enables_a_mode_family() {
        const popup = openAnalysis();
        const parameters = findChild(popup, "magnetic.parameters");
        verify(parameters && parameters.visible, "The dialog offers the Parameters selector before Start");
        compare(parameters.displayText, "parameters: Moments", "Moments must be selected without a prior edit");
        press(findChild(popup, "magnetic.listView"));
        const table = findChild(popup, "magnetic.list");
        verify(table, "The default Moments choice lists magnetic groups");
        const index = table.sourceModel.find(i => popup.selectable(i));
        verify(index !== undefined, "A listed group with an allowed moment can be selected");
        let checkbox = null;
        tryVerify(() => {
            checkbox = Ui.find(table, "magnetic.row." + index, true);
            return checkbox !== null;
        }, 2000, "The list renders the selected group checkbox");
        press(checkbox);
        const row = Session.project.structures.count;
        press(findChild(popup, "magnetic.add"));
        tryCompare(Session.project.structures, "count", row + 1, 30000, "Add creates the chosen magnetic child");
        const child = Session.project.structureAt(row);
        verify(child.magnetic, "The added Structure row is magnetic");
        compare(child.modeFamilies.length, 0, "Default Add leaves every mode family disabled");

        for (const dialog of Probe.objectsWithProperty(app, "opened"))
            if (dialog.opened && typeof dialog.close === "function")
                dialog.close();
        Ui.selectSidebarTab(test, Ui.page(app), "basic");
        Ui.expandGroup(test, Probe, app, "group.structures");
        Ui.click(test, Probe, app, "structures.modes." + row);
        const cell = Ui.find(Ui.page(app), "structures.modes." + row);
        const menu = findChild(cell, cell.objectName + ".menu");
        verify(menu, "The added structure owns its Modes menu");
        tryCompare(menu, "opened", true, 2000, "The Modes column opens its menu");
        const options = Array.from({
            length: menu.count
        }, (_, i) => menu.itemAt(i));
        press(options.find(item => item.objectName.endsWith(".option.mag")));
        tryVerify(() => child.modeFamilies.join(",") === "mag", 5000, "The Modes column can switch the atom-based child to magnetic modes");
    }
}
