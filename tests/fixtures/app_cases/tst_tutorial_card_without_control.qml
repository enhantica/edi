// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app
import "../projects/ExampleRoots.js" as ExampleRoots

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

    Component {
        id: pressArea
        MouseArea {
            property int presses: 0
            anchors.fill: parent
            z: 1000
            onPressed: ++presses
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
        verify(Session.openProject(ExampleRoots.fixedUrl("pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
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
        resize(1440, 900);
        Preferences.sideBarInstead = false;
        Preferences.sideBarBeside = true;
    }
    function resize(width, height) {
        window.width = width;
        window.height = height;
        tryVerify(() => window.contentItem.width === width && !AppState.sideMoving, 5000);
        wait(300);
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
    // What lies where the undrawn card would be takes the press, and the card's buttons there do not.
    function test_an_undrawn_card_takes_no_presses() {
        begin("analysis", "test.lateControl");
        compare(panel.opacity, 0);
        const under = pressArea.createObject(window.contentItem), step = panel.step;
        const buttons = ["tutorial.stop", "tutorial.next"].map(name => findChild(panel.contentItem, name));
        for (const button of [...buttons, panel.contentItem]) {
            const at = button.mapToItem(panel.contentItem.parent, button.width / 2, button.height / 2), before = under.presses;
            const place = window.contentItem.mapFromItem(panel.parent, panel.cardOrigin.x + at.x, panel.cardOrigin.y + at.y);
            mouseClick(window.contentItem, place.x, place.y);
            compare(under.presses, before + 1, button.objectName);
        }
        verify(panel.tutorial !== null);
        compare(panel.step, step);
        under.destroy();
        // Drawn, it takes them again.
        const made = lateControl.createObject(item("workflow.analysis.mainContent") ?? window.contentItem);
        tryVerify(() => painted(), 5000);
        mouseClick(buttons[0]);
        tryVerify(() => panel.tutorial === null);
        made.destroy();
    }
    // The learner's own switch hides the side the control is in.
    function test_the_card_stays_for_the_other_side_data() {
        return [
            {
                tag: "sidebar closed",
                size: Qt.size(1440, 900),
                target: "parameters.category"
            },
            {
                tag: "main view in a small window",
                size: Qt.size(360, 640),
                target: "parameters.category"
            },
            {
                tag: "sidebar in a small window",
                size: Qt.size(360, 640),
                target: "chart.view.main"
            }
        ];
    }
    function test_the_card_stays_for_the_other_side(row) {
        resize(row.size.width, row.size.height);
        begin("analysis", row.target);
        tryVerify(() => painted() && panel.outlineBox.visible, 5000);
        const turn = findChild(window, "appBar.button.sideBar");
        turn.clicked();
        tryVerify(() => !AppState.sideMoving && !panel.outlineBox.visible, 5000);
        wait(1000);
        verify(item(row.target) === null, "its side is hidden");
        verify(painted());
        turn.clicked();
        tryVerify(() => painted() && panel.outlineBox.visible, 5000);
    }
    // The app bar below 600 px leaves out some of its buttons.
    function test_the_card_asks_for_a_larger_window_data() {
        return [
            {
                tag: "appBar.button.reset",
                shown: false
            },
            {
                tag: "appBar.button.toolTips",
                shown: false
            },
            {
                tag: "appBar.button.undo",
                shown: true
            }
        ];
    }
    function test_the_card_asks_for_a_larger_window(row) {
        resize(560, 800);
        begin("analysis", row.tag);
        tryVerify(() => painted(), 5000);
        compare(panel.outlineBox?.visible ?? false, row.shown);
        compare(findChild(panel.contentItem, "tutorial.targetHelp").visible, !row.shown);
        compare(panel.targetHelp, row.shown ? "" : "Make the window larger to see this.");
        resize(1440, 900);
        tryVerify(() => painted() && panel.outlineBox.visible && panel.targetHelp === "", 5000);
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
    // The filter was set before the step began.
    function test_the_card_shows_for_a_row_filtered_before() {
        begin("analysis", "parameters.nameFilter");
        const filter = item("parameters.nameFilter");
        filter.text = "no such name";
        filter.textEdited();
        panel.stop();
        tryVerify(() => panel.tutorial === null);
        begin("analysis", "parameters.free@structure.cell.length_a");
        compare(filter.text, "no such name");
        tryVerify(() => painted(), 5000);
        filter.text = "";
        filter.textEdited();
        tryVerify(() => painted() && panel.outlineBox.visible, 5000);
        panel.stop();
        tryVerify(() => panel.tutorial === null);
        begin("analysis", "parameters.free@structure.no_such_parameter");
        compare(panel.opacity, 0, "a parameter the project does not have");
    }
    // Entry of a menu, which the step before opens.
    function beginMenu(check) {
        beginAll("structure", "basic", [["structures.load", "menu:structures.load.web"], ["structures.load.web", check], ["appBar.workflow", ""]]);
        panel.forward();
        tryVerify(() => panel.step === panel.firstStep + 1 && painted() && panel.placedTarget?.objectName === "structures.load.web", 8000);
        // A key goes to the active window.
        window.requestActivate();
        tryVerify(() => window.active, 5000, "the app's window takes the key");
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
