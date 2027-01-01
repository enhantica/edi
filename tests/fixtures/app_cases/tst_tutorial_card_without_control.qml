// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// A step that names a control the page does not have, or keeps hidden, shows no card until the control is there. The card
// stays for what the user can bring back, points at a folded group's header, and a step that names no control always shows it.
TestCase {
    id: test

    name: "TutorialCardWithoutControl"
    when: windowShown

    property var window: null
    property var panel: null

    Component {
        id: lateControl
        Rectangle {
            objectName: "test.lateControl"
            x: 300
            y: 300
            width: 120
            height: 30
        }
    }

    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        window.width = 1440;
        window.height = 900;
        window.visible = true;
        panel = findChild(window, "tutorialPanel");
        verify(panel);
        verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
        tryVerify(() => !Session.project.calculating && Session.project.readyForEdit(), 60000);
        // The pages are built one after another.
        tryVerify(() => ItemLocator.find(window, "appBar.tab.report").enabled, 60000);
    }
    function cleanupTestCase() {
        Session.closeProject();
        window?.destroy();
    }
    function cleanup() {
        panel.stop();
        tryVerify(() => panel.tutorial === null);
    }

    // A tutorial of one step, on a page and sidebar tab.
    function begin(page, target, tab = "basic") {
        beginAll(page, tab, [[target, ""]]);
    }
    // The same for several steps, each a control and what its step waits for.
    function beginAll(page, tab, steps) {
        const made = Object.assign({}, ApplicationInfo.tutorials().find(entry => entry.id === "lesson-1.3"));
        const like = made.steps.find(entry => entry.kind !== "introduction");
        made.steps = steps.map(([target, check]) => Object.assign({}, like, {
                title: "A step",
                text: "Its text.",
                page,
                target,
                tab,
                check,
                reads: []
            }));
        panel.begin(made, false);
        tryVerify(() => panel.opened && !panel.settling && !panel.revealing, 15000);
        wait(1500);
    }
    function item(name) {
        return ItemLocator.find(window, name);
    }
    // Whether the card is painted: its ground just inside its upper left corner.
    function painted() {
        return panel.opacity === 1 && Qt.colorEqual(grabImage(window.contentItem).pixel(Math.round(panel.x + 9), Math.round(panel.y + 5)), panel.fill);
    }

    function test_no_card_until_the_control_is_there() {
        begin("analysis", "test.lateControl");
        compare(panel.opacity, 0);
        const made = lateControl.createObject(item("workflow.analysis.mainContent") ?? window.contentItem);
        tryVerify(() => painted() && panel.outlineBox.visible, 5000, "the card comes with its control");
        made.destroy();
    }
    function test_no_card_for_a_hidden_control() {
        begin("analysis", "appBar.button.undo");
        tryVerify(() => painted(), 5000);
        const control = panel.placedTarget;
        control.visible = false;
        tryCompare(panel, "opacity", 0);
        control.visible = true;
        tryVerify(() => painted() && panel.outlineBox.visible, 5000, "the card is back with its control");
    }
    function test_a_step_without_a_control_shows_its_card() {
        begin("analysis", "");
        tryVerify(() => painted(), 5000);
    }
    function test_the_card_stays_for_another_tab() {
        begin("analysis", "parameters.category");
        tryVerify(() => painted() && panel.outlineBox.visible, 5000);
        item("sideBar.tab.settings").click();
        tryVerify(() => !panel.outlineBox.visible, 5000);
        wait(1000);
        verify(painted());
    }
    function test_a_folded_group_is_pointed_at() {
        begin("experiment", "background.type");
        tryVerify(() => painted() && panel.outlineBox.visible, 5000);
        const group = item("group.background");
        verify(group.collapsible && !group.collapsed);
        group.collapsed = true;
        tryVerify(() => panel.placedTarget === group && panel.outlineBox.visible && painted(), 5000, "the card points at the group");
        wait(1000);
        // Round the header alone, drawn here as a folded group is: its title's line and no content.
        const frame = ItemLocator.sceneRect(panel.outlineBox), header = ItemLocator.visibleRect(group);
        verify(Math.abs(frame.y - header.y) < 8 && Math.abs(frame.height - header.height) < 12, `${frame} round ${header}`);
        verify(panel.side !== "", "with its pointer");
        group.collapsed = false;
        tryVerify(() => panel.placedTarget?.objectName === "background.type" && painted() && panel.outlineBox.visible, 5000);
    }
    function test_the_card_stays_for_a_filtered_row() {
        begin("analysis", "parameters.free@structure.cell.length_a");
        tryVerify(() => painted() && panel.outlineBox.visible, 5000);
        const filter = item("parameters.nameFilter");
        filter.text = "no such name";
        filter.textEdited();
        tryVerify(() => !panel.outlineBox.visible, 5000);
        wait(1000);
        verify(painted());
        filter.text = "";
        filter.textEdited();
        tryVerify(() => painted() && panel.outlineBox.visible, 5000);
    }
    // Entry of a menu, which the step before opens.
    function beginMenu(check) {
        beginAll("structure", "basic", [["structures.load", "menu:structures.load.web"], ["structures.load.web", check], ["appBar.workflow", ""]]);
        panel.forward();
        tryVerify(() => panel.step === panel.firstStep + 1 && painted() && panel.placedTarget?.objectName === "structures.load.web", 8000);
        keyClick(Qt.Key_Escape);
    }
    function test_the_card_stays_for_a_closed_menu() {
        beginMenu("web-dialog:structure");
        tryVerify(() => !panel.outlineBox.visible, 5000, "the menu is closed");
        wait(1000);
        verify(painted());
    }
    function test_back_shows_the_card_of_a_closed_menu() {
        beginMenu("menu-closed:structures.load.web");
        tryVerify(() => panel.step === panel.firstStep + 2 && painted(), 8000, "closing the menu was the step's action");
        panel.back();
        tryVerify(() => panel.step === panel.firstStep + 1 && !panel.settling, 8000);
        tryVerify(() => painted(), 5000);
    }
}
