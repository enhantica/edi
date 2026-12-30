// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import EasyApplication.Gui.Globals as EaGlobals
import EasyApplication.Gui.Style as EaStyle

import edi.app
import edi.app.test
import ReportAcceptance 1.0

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
        ask("");
        AppState.takeHeldTyping();
        resize(1400);
    }
    function ask(side) {
        AppState.tutorialRunning = side !== "";
        AppState.stepAsk = side === "" ? null : {
            run: 0,
            side: side,
            number: ++AppState.asked
        };
    }
    function resize(width) {
        window.width = width;
        tryCompare(AppSizes, "appWidth", width);
    }
    // Blue where its side is shown; a pointer over it would make it blue as well.
    function lit(item, shown) {
        mouseMove(window.contentItem, 5, window.height / 2);
        tryVerify(() => Qt.colorEqual(item.contentItem.color, shown ? EaStyle.Colors.themeAccent : EaStyle.Colors.themeForeground), 5000, `${item.objectName} ${shown}`);
    }
    function both() {
        tryVerify(() => main.visible && side.visible && Math.abs(main.width + side.width - window.width) < 1);
        lit(button, true);
    }
    function alone(item, other) {
        tryVerify(() => item.visible && !other.visible && Math.abs(item.width - window.width) < 1 && item.x === 0);
        lit(button, item.objectName.endsWith(".sidebarHost"));
    }

    property var drawnWidths: []
    property bool recordingWidth: false
    Connections {
        target: main
        function onWidthChanged() { test.recordMainWidth(); }
        function onVisibleChanged() { test.recordMainWidth(); }
    }
    function recordMainWidth() {
        if (!recordingWidth)
            return;
        const width = main.visible ? main.width : 0;
        if (drawnWidths.length === 0 || Math.abs(drawnWidths[drawnWidths.length - 1] - width) > 0.5)
            drawnWidths.push(width);
    }
    function sidebarFrame(milliseconds) {
        verify(SettingsProof.stepAnimationClock(milliseconds), "The sidebar and assistant timing share a controlled Qt animation clock");
        window.update();
        verify(waitForRendering(window.contentItem), "Each position is measured after the actual window draws");
        recordMainWidth();
        return {x: side.mapToItem(window.contentItem, 0, 0).x, visible: side.visible};
    }
    function test_sidebar_slides_through_drawn_positions_data() {
        const rows = [];
        for (const width of ["small", "wide"])
            for (const edge of ["Left", "Right"])
                for (const mode of ["animated", "off", "reverse"])
                    rows.push({tag: `${width}-${edge}-${mode}`, narrow: width === "small", edge, mode});
        return rows;
    }
    function test_sidebar_slides_through_drawn_positions(data) {
        const priorSide = Preferences.sideBarSide, duration = EaStyle.Times.translationChange;
        const animated = data.mode !== "off", sign = data.edge === "Left" ? -1 : 1;
        Preferences.sideBarSide = data.edge;
        Preferences.sideBarBeside = false;
        resize(data.narrow ? wide - 1 : 1400);
        alone(main, side);
        verify(duration > 0, "The assistant's translation duration provides a positive timing reference");
        if (!animated)
            EaStyle.Times.translationChange = 0;
        verify(SettingsProof.beginAnimationClock(), "The test takes the animation clock before the actual sidebar click");
        try {
            const frameTime = 16;
            const before = main.width;
            const middle = frame => frame.visible && sign * (frame.x - openX) > 1
                && sign * (frame.x - openX) < sideWidth - 1;
            let sideWidth = side.width;
            if (data.narrow)
                sideWidth = window.width;
            const openX = sign < 0 ? 0 : window.width - sideWidth;
            drawnWidths = [];
            recordingWidth = true;
            recordMainWidth();
            mouseClick(button, button.width / 2, button.height / 2, Qt.LeftButton, Qt.NoModifier, 0);
            let opening = false, beganAt = null;
            for (let elapsed = frameTime; elapsed <= duration + frameTime; elapsed += frameTime) {
                const frame = sidebarFrame(frameTime);
                opening = opening || middle(frame);
                if (beganAt === null && frame.visible && Math.abs(frame.x - openX) < 1)
                    beganAt = elapsed;
                if (data.mode === "reverse" && elapsed >= duration / 2) {
                    verify(middle(frame), "The second press occurs while the sidebar is drawn between its endpoints");
                    mouseClick(button, button.width / 2, button.height / 2, Qt.LeftButton, Qt.NoModifier, 0);
                    const reversed = sidebarFrame(frameTime);
                    verify(reversed.visible && middle(reversed), "The first reversed frame is still between the same endpoints");
                    verify(sign * (reversed.x - frame.x) >= -1, "The first reversed frame stops moving toward the open position");
                    let turned = false;
                    for (let time = 0; time <= duration; time += frameTime) {
                        const returning = sidebarFrame(frameTime);
                        turned = turned || (middle(returning) && sign * (returning.x - frame.x) > 1);
                    }
                    verify(turned, "A drawn frame moves back toward the closing edge after the second press");
                    verify(!side.visible && main.visible && Math.abs(main.width - before) < 1,
                           "Reversing the slide returns the original main view and hides the sidebar");
                    return;
                }
            }
            verify(side.visible && Math.abs(side.mapToItem(window.contentItem, 0, 0).x - openX) < 1,
                   "The sidebar settles on the selected edge of the small or wide window");
            const openedWidth = data.narrow ? 0 : window.width - sideWidth;
            const openWidths = drawnWidths;
            drawnWidths = [openedWidth];
            mouseClick(button, button.width / 2, button.height / 2, Qt.LeftButton, Qt.NoModifier, 0);
            let closing = false, closedAt = null;
            for (let elapsed = frameTime; elapsed <= duration + frameTime; elapsed += frameTime) {
                const frame = sidebarFrame(frameTime);
                closing = closing || middle(frame);
                if (closedAt === null && !frame.visible)
                    closedAt = elapsed;
            }
            verify(!side.visible, "The sidebar is gone after its closing transition");
            compare([opening, closing], [animated, animated], "Opening and closing draw intermediate positions only with animations enabled");
            if (animated)
                verify(beganAt !== null && Math.abs(beganAt - duration) <= 2 * frameTime,
                       "The sidebar reaches its open endpoint in the assistant's translation duration; observed " + beganAt);
            else
                compare(beganAt, frameTime, "With animations off the first drawn frame is already open");
            compare(openWidths.length, 2, "Opening changes the displayed main width exactly once");
            fuzzyCompare(openWidths[openWidths.length - 1], openedWidth, 0.5, "The main view is either full width, hidden, or beside the settled sidebar");

            if (animated)
                verify(closedAt !== null && Math.abs(closedAt - duration) <= 2 * frameTime,
                       "The sidebar is hidden in the assistant's translation duration; observed " + closedAt);
            else
                compare(closedAt, frameTime, "With animations off the first drawn frame is already closed");
            compare(drawnWidths.length, 2, "Closing changes the displayed main width exactly once");
            fuzzyCompare(drawnWidths[drawnWidths.length - 1], before, 0.5, "Closing restores the exact former main width");
        } finally {
            recordingWidth = false;
            SettingsProof.endAnimationClock();
            EaStyle.Times.translationChange = duration;
            Preferences.sideBarSide = priorSide;
        }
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
    function sideField(group, name) {
        findChild(side, group).collapsed = false;
        tryVerify(() => findChild(side, name)?.visible ?? false);
        return findChild(side, name);
    }
    function type(text) {
        for (const letter of text)
            keyClick(letter);
    }
    // The editor in the menu of a parameter's field, opened as a click on the field does.
    function openEditor() {
        const field = sideField("group.cell", "cell.length_a");
        // The groups and the sidebar slide to their places first.
        let last = "";
        const rests = () => {
            const now = String(field.mapToItem(null, 0, 0));
            const same = now === last;
            last = now;
            wait(150);
            return same;
        };
        tryVerify(rests);
        mouseClick(field);
        const editor = popupEditor();
        tryVerify(() => editor.activeFocus);
        return editor;
    }
    function popupEditor() {
        const find = () => ItemLocator.findAnywhere(window, "cell.length_a.menu.popup.value");
        tryVerify(() => find() !== null);
        return find();
    }
    function test_text_being_typed_stays_data() {
        return [
            {
                tag: "minus by mouse",
                typed: "-",
                away: () => mouseClick(button)
            },
            {
                tag: "exponent by keyboard",
                typed: "7e-",
                away: () => keyClick(Qt.Key_F6)
            },
            {
                tag: "whole number by mouse",
                typed: "3.9",
                away: () => mouseClick(button)
            },
            {
                tag: "whole number by keyboard",
                typed: "3.9",
                away: () => keyClick(Qt.Key_F6)
            },
            {
                tag: "minus over a resize",
                typed: "-",
                wide: true,
                away: () => resize(800)
            },
            {
                tag: "number for a step",
                typed: "3.9",
                away: () => ask("main"),
                back: () => ask("")
            },
        ];
    }
    function test_text_being_typed_stays(data) {
        window.requestActivate();
        tryVerify(() => window.active);
        if (!data.wide) {
            resize(800);
            mouseClick(button);
            alone(side, main);
        }
        const before = Session.project.currentStructure.cell.lengthA.value;
        const editor = openEditor();
        type(data.typed);
        compare(editor.text, data.typed);
        data.away();
        alone(main, side);
        verify(!editor.activeFocus);
        wait(400);
        compare(editor.text, data.typed);
        compare(Session.project.currentStructure.cell.lengthA.value, before);
        if (data.back)
            data.back();
        else
            mouseClick(button);
        alone(side, main);
        tryVerify(() => editor.activeFocus && editor.visible);
        compare(editor.text, data.typed);
        // Typing goes on where it stopped.
        wait(400);
        type("5");
        compare(editor.text, data.typed + "5");
        compare(Session.project.currentStructure.cell.lengthA.value, before);
        keyClick(Qt.Key_Escape);
        tryVerify(() => !editor.activeFocus);
        compare(Session.project.currentStructure.cell.lengthA.value, before);
    }
    function test_a_cell_being_typed_into_stays() {
        resize(800);
        mouseClick(button);
        alone(side, main);
        const field = sideField("group.atom_site", "atomSite.label.0");
        const before = Session.project.currentStructure.atomSites.text(0, "label");
        window.requestActivate();
        tryVerify(() => window.active);
        field.forceActiveFocus();
        field.selectAll();
        type("la9");
        mouseClick(button);
        alone(main, side);
        compare(Session.project.currentStructure.atomSites.text(0, "label"), before);
        mouseClick(button);
        alone(side, main);
        tryVerify(() => field.activeFocus);
        compare(field.text, "la9");
        keyClick(Qt.Key_Return);
        compare(Session.project.currentStructure.atomSites.text(0, "label"), "la9");
        Session.project.undo();
    }
    // The workflow tabs keep clear of the buttons at both sides of the app bar.
    function test_the_app_bar_has_room_data() {
        return [360, 480, 599, 600, 700, 800, 1400].map(width => ({
                    tag: String(width),
                    width: width
                }));
    }
    function test_the_app_bar_has_room(data) {
        resize(data.width);
        const edges = item => [item.mapToItem(null, 0, 0).x, item.mapToItem(null, item.width, 0).x];
        const buttons = window.appBar.children[0];
        const first = findChild(window, "appBar.tab.home");
        const last = findChild(window, "appBar.tab.report");
        tryVerify(() => edges(first)[0] >= edges(buttons)[1] && edges(last)[1] <= edges(button)[0]);
        if (data.width >= 800)
            verify(Math.abs((edges(first)[0] + edges(last)[1] - window.width) / 2) < 1);
    }
    // The button says what a click does.
    function test_the_button_names_its_action() {
        compare(button.Accessible.name, "Hide the sidebar");
        mouseClick(button);
        compare(button.Accessible.name, "Show the sidebar");
        resize(800);
        compare(button.Accessible.name, "Show the sidebar");
        mouseClick(button);
        compare(button.Accessible.name, "Show the main view");
    }
    // A chart rests while its side is not shown, on the tab it had.
    function test_the_main_view_rests_while_hidden() {
        resize(800);
        const view = AppState.mainView;
        tryVerify(() => view.drawn);
        const tab = view.tabIndex;
        mouseClick(button);
        alone(side, main);
        verify(!view.drawn && view.shown);
        mouseClick(button);
        alone(main, side);
        verify(view.drawn);
        compare(view.tabIndex, tab);
    }
    function test_show_evolution_shows_the_main_view() {
        AppState.open(AppState.Page.Analysis);
        const page = "workflow.analysis.";
        tryVerify(() => findChild(window.contentItem, page + "mainContent") !== null);
        const plot = findChild(window.contentItem, page + "mainContent");
        const table = findChild(window.contentItem, page + "sidebarHost");
        resize(800);
        mouseClick(button);
        alone(table, plot);
        AppState.reveal("main");
        alone(plot, table);
        verify(Preferences.sideBarInstead);
        mouseClick(button);
        alone(table, plot);
        AppState.reveal("main");
        resize(1400);
        resize(800);
        alone(table, plot);
        AppState.open(AppState.Page.Structure);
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
        // The status bar belongs to neither side, so the user's choice comes back.
        panel.next();
        tryVerify(() => !panel.settling, 10000);
        alone(main, side);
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
    }    // A step about the main view is seen with the assistant open; the assistant comes back after it.
    function test_a_step_goes_before_the_open_assistant() {
        const robot = findChild(window, "assistant.toggle");
        if (!ApplicationInfo.assistantBuilt || !ApplicationInfo.assistantAvailable)
            skip("the assistant is not available here");
        resize(800);
        mouseClick(robot);
        tryVerify(() => side.visible && !main.visible);
        lit(robot, true);
        ask("main");
        alone(main, side);
        lit(robot, false);
        verify(window.assistantPanelShown);
        tryVerify(() => !window.assistantPanelVisible);
        mouseClick(robot);
        lit(robot, true);
        tryVerify(() => window.assistantPanelVisible && !main.visible);
        // Opened during the step, it waits for the step's end.
        mouseClick(robot);
        ask("main");
        alone(main, side);
        mouseClick(robot);
        verify(window.assistantPanelShown);
        alone(main, side);
        ask("");
        lit(robot, true);
        // A window made small with both open keeps to the order too.
        resize(1400);
        ask("main");
        lit(robot, true);
        resize(800);
        alone(main, side);
        ask("");
        mouseClick(robot);
        alone(main, side);
        verify(!Preferences.sideBarInstead && Preferences.sideBarBeside);
    }
    // Text typed into the sidebar outlives the assistant laid over it.
    function test_typing_outlives_the_assistant() {
        const robot = findChild(window, "assistant.toggle");
        if (!ApplicationInfo.assistantBuilt || !ApplicationInfo.assistantAvailable)
            skip("the assistant is not available here");
        window.requestActivate();
        tryVerify(() => window.active);
        const before = Session.project.currentStructure.cell.lengthA.value;
        const editor = openEditor();
        type("-");
        mouseClick(robot);
        lit(robot, true);
        wait(600);
        verify(!editor.activeFocus);
        compare(editor.text, "-");
        mouseClick(robot);
        lit(robot, false);
        tryVerify(() => editor.activeFocus);
        wait(600);
        verify(editor.activeFocus);
        compare(editor.text, "-");
        keyClick(Qt.Key_Escape);
        compare(Session.project.currentStructure.cell.lengthA.value, before);
    }
    // Export is in the sidebar, which hides the preview in a small window: the saved report has its charts all the same.
    Image {
        id: figure
        width: 600
        height: 400
        z: 1000
        visible: false
    }
    function test_the_saved_report_has_its_charts() {
        AppState.open(AppState.Page.Report);
        tryVerify(() => findChild(window, "report.preview") !== null, 20000);
        const preview = findChild(window, "report.preview");
        let page = preview;
        while (page.saving === undefined)
            page = page.parent;
        resize(800);
        figure.parent = window.contentItem;
        const drawn = [];
        for (const inSidebar of [false, true]) {
            Preferences.sideBarInstead = inSidebar;
            tryCompare(AppState, "mainShown", !inSidebar);
            page.saving = true;
            tryVerify(() => Session.project.report.complete && !Session.project.report.calculating, 20000);
            wait(2000);
            let images = undefined;
            preview.grabFigures(made => images = made);
            tryVerify(() => images !== undefined, 25000);
            page.saving = false;
            verify(images && images["pattern-0"]);
            figure.source = images["pattern-0"].url;
            figure.visible = true;
            tryCompare(figure, "status", Image.Ready);
            wait(100);
            drawn.push(grabImage(figure));
            figure.visible = false;
            figure.source = "";
        }
        if (!drawn[0].equals(drawn[1])) {
            drawn[0].save("report-main.png");
            drawn[1].save("report-sidebar.png");
            fail("the saved chart is not the same with the sidebar shown");
        }
        AppState.open(AppState.Page.Structure);
    }
}
