// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle

import edi.app
import edi.app.test

// A window with room for both shows the main view and the sidebar, a smaller one either of them (edi ADR-0103).
TestCase {
    id: test

    name: "SmallWindows"
    when: windowShown

    property var window: null
    property var panel: null
    property Item main: null
    property Item side: null
    property Item button: null
    property int wide: 0

    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        verify(window);
        // Keys go to the window of the test case.
        test.parent = window.contentItem;
        window.width = 1400;
        window.height = 900;
        window.visible = true;
        verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
        // The widest tab bar, the Analysis page's, sets the width that keeps both sides.
        AppState.open(AppState.Page.Analysis);
        tryVerify(() => (AppSizes.mainTabsWidths["analysis"] ?? 0) > 0, 30000);
        wide = AppSizes.switchWidth;
        AppState.open(AppState.Page.Structure);
        tryVerify(() => findChild(window.contentItem, "workflow.structure.sidebarHost") !== null, 20000);
        main = findChild(window.contentItem, "workflow.structure.mainContent");
        side = findChild(window.contentItem, "workflow.structure.sidebarHost");
        button = findChild(window, "appBar.button.sideBar");
        panel = findChild(window, "tutorialPanel");
        verify(main && side && button && panel);
    }
    function cleanupTestCase() {
        Session.closeProject();
        window.destroy();
    }
    function init() {
        failOnWarning(/(WorkflowPage|AppState|Main)\.qml.*(TypeError|ReferenceError|Binding loop)/);
        Preferences.sideBarBeside = true;
        Preferences.sideBarInstead = false;
        resize(1400);
    }
    function resize(width) {
        window.width = width;
        tryCompare(AppSizes, "appWidth", width);
    }
    // Blue where its side is shown; a pointer over it would make it blue as well.
    function lit(item, shown) {
        mouseMove(window.contentItem, 5, window.height / 2);
        tryVerify(() => Qt.colorEqual(item.contentItem.color, shown ? EaStyle.Colors.themeAccent : EaStyle.Colors.themeForeground));
    }
    function both() {
        tryVerify(() => main.visible && side.visible && Math.abs(main.width + side.width - window.width) < 1);
        lit(button, true);
    }
    function alone(item, other) {
        tryVerify(() => item.visible && !other.visible && Math.abs(item.width - window.width) < 1 && item.x === 0);
        lit(button, item === side);
    }

    function test_either_side_below_the_width_for_both() {
        resize(wide);
        both();
        resize(wide - 1);
        alone(main, side);
        mouseClick(button);
        alone(side, main);
        // The choice of a small window is its own.
        resize(1400);
        both();
        resize(700);
        alone(side, main);
        mouseClick(button);
        alone(main, side);
    }
    function test_a_wide_window_hides_the_sidebar() {
        both();
        mouseClick(button);
        alone(main, side);
        verify(!Preferences.sideBarBeside);
        resize(800);
        alone(main, side);
        mouseClick(button);
        alone(side, main);
        resize(1400);
        alone(main, side);
        mouseClick(button);
        both();
    }
    // The switch does what a click elsewhere does: what is typed is taken.
    function test_nothing_typed_is_lost() {
        resize(800);
        mouseClick(button);
        alone(side, main);
        findChild(side, "group.atom_site").collapsed = false;
        tryVerify(() => findChild(side, "atomSite.label.0")?.visible ?? false);
        const field = findChild(side, "atomSite.label.0");
        window.requestActivate();
        tryVerify(() => window.active);
        field.forceActiveFocus();
        field.selectAll();
        for (const letter of "la9")
            keyClick(letter);
        compare(field.text, "la9");
        mouseClick(button);
        alone(main, side);
        mouseClick(button);
        alone(side, main);
        compare(findChild(side, "atomSite.label.0").text, "la9");
        compare(Session.project.currentStructure.atomSites.text(0, "label"), "la9");
        Session.project.undo();
    }
    function test_a_tutorial_shows_the_side_of_its_step() {
        resize(800);
        alone(main, side);
        const step = (target, more) => Object.assign({
                page: "structure",
                target: target,
                files: false,
                text: "Look at this."
            }, more ?? {});
        panel.begin({
            id: "fixture-small-windows",
            title: "Both sides",
            steps: [step("mainArea.tab.structure"), step("cell.length_a", {
                    tab: "basic"
                }), step("statusBar.structures"), step("mainArea.tab.structure")]
        }, false);
        tryVerify(() => panel.opened);
        alone(main, side);
        panel.next();
        alone(side, main);
        tryVerify(() => !panel.settling, 10000);
        verify(ItemLocator.shown(findChild(side, "cell.length_a")));
        panel.next();
        tryVerify(() => !panel.settling, 10000);
        alone(side, main);
        panel.next();
        alone(main, side);
        panel.stop();
        tryVerify(() => !panel.opened);
        alone(main, side);
        verify(!Preferences.sideBarInstead);

        // Beside the main view a hidden sidebar comes back for its step only.
        resize(1400);
        mouseClick(button);
        alone(main, side);
        panel.begin({
            id: "fixture-small-windows",
            title: "Both sides",
            steps: [step("cell.length_a", {
                    tab: "basic"
                }), step("mainArea.tab.structure")]
        }, false);
        both();
        panel.stop();
        tryVerify(() => !panel.opened);
        alone(main, side);
        verify(!Preferences.sideBarBeside);
    }
    function test_only_one_button_is_blue() {
        const robot = findChild(window, "assistant.toggle");
        verify(robot);
        compare(robot.fontIcon, "ed:assistant");
        if (!ApplicationInfo.assistantBuilt || !ApplicationInfo.assistantAvailable)
            skip("the assistant is not available here");
        mouseClick(robot);
        lit(robot, true);
        lit(button, false);
        compare(robot.fontIcon, "ed:assistant");
        mouseClick(button);
        lit(robot, false);
        lit(button, true);
        both();
        resize(800);
        alone(main, side);
        mouseClick(robot);
        lit(robot, true);
        lit(button, false);
        tryVerify(() => !main.visible);
        mouseClick(robot);
        lit(robot, false);
        alone(main, side);
        mouseClick(robot);
        lit(robot, true);
        mouseClick(button);
        lit(robot, false);
        alone(side, main);
    }
}
