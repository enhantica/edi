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
    property int usualTime: 0

    function initTestCase() {
        usualTime = EaStyle.Times.translationChange;
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        verify(window);
        // Keys go to the window of the test case.
        test.parent = window.contentItem;
        window.width = 1400;
        window.height = 900;
        window.visible = true;
        verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
        // The widest tab bar, the Analysis page's, sets the width that keeps both sides.
        AppState.open(AppState.Page.Analysis);
        tryVerify(() => (AppSizes.mainTabsWidths["analysis"] ?? 0) > 0, 30000);
        wide = AppSizes.switchWidth;
        openStructure();
        button = findChild(window, "appBar.button.sideBar");
        panel = findChild(window, "tutorialPanel");
        verify(main && side && button && panel);
    }
    // Another project makes the pages anew.
    function openStructure() {
        AppState.open(AppState.Page.Structure);
        // A page is found while it is still being built, and the robot answers only on a finished one.
        tryVerify(() => window.pagesWanted > 0 && window.pagesBuilt === window.pagesWanted && !window.pagesSlide, 20000);
        main = findChild(window.contentItem, "workflow.structure.mainContent");
        side = findChild(window.contentItem, "workflow.structure.sidebarHost");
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
        AppState.heldInSide = null;
        AppState.heldInMain = null;
        resize(1400);
        settled();
    }
    // Asks as a tutorial's step does: for a side, for neither (""), or with no tutorial at all.
    function ask(side) {
        AppState.tutorialRunning = side !== "";
        AppState.stepAsk = side === "" ? null : {
            run: 0,
            side: side,
            number: ++AppState.asked
        };
    }
    // Presses once nothing moves: until then no press is taken.
    function press(item) {
        tryVerify(() => !AppState.moving);
        mouseClick(item);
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

    // Every frame drawn: where the sidebar's outer edge is, the parts of it in sight and the main view's width.
    property var frames: null
    Connections {
        target: test.window
        function onFrameSwapped() {
            test.frames?.push(test.frame());
        }
    }
    function frame() {
        const x = side.mapToItem(null, 0, 0).x;
        const out = Preferences.sideBarOnLeft ? -x : x + side.width - window.width;
        return {
            in: side.visible ? side.width - out : 0,
            width: side.width,
            main: main.visible ? main.width : 0
        };
    }
    function changes(values) {
        return values.filter((value, index) => index > 0 && Math.abs(value - values[index - 1]) > 0.5).length;
    }
    function rising(values, sign) {
        return values.every((value, index) => index === 0 || sign * (value - values[index - 1]) >= -0.5);
    }
    function cleanup() {
        // Also where a case has failed: what it changed would fail those after it.
        InputPause.clock = undefined;
        EaStyle.Times.translationChange = usualTime;
        AppState.movingLimit = 400;
        // A parameter's menu left open takes the next case's first press. Its first Escape is for the text.
        tryVerify(() => {
            const open = ItemLocator.findAnywhere(window, "cell.length_a.menu.popup.value") !== null || (window.activeFocusItem?.objectName ?? "").endsWith(".popup.value");
            if (open)
                keyClick(Qt.Key_Escape);
            return !open;
        });
    }
    // In a new width the page slides to its place as well.
    function settled() {
        tryVerify(() => !AppState.sideMoving && !window.pagesSlide);
        wait(50);
    }
    function record(act) {
        settled();
        frames = [frame()];
        act();
        tryVerify(() => frames.length > 2 && !AppState.slide.running && AppState.slidesIn === AppState.sideShown && AppState.sideStands === AppState.slidesIn);
        wait(50);
        const seen = frames.concat([frame()]);
        frames = null;
        return seen;
    }
    // A scan's tab bar is longer than a pattern's: a pattern opened after it has the room its own bar needs.
    function test_switch_follows_the_tabs_shown() {
        // A page of its own, as narrow as nothing once the case is over: the real pages keep their bars.
        const page = "case", pattern = "structure pattern", scan = "structure pattern evolution";
        AppSizes.noteMainTabs(page, 1, pattern);
        const before = AppSizes.switchWidth;
        AppSizes.noteMainTabs(page, 900, scan);
        const longer = AppSizes.switchWidth;
        verify(longer > before, "the longer bar needs a wider window");
        // No project for a moment keeps it; the same tabs, a little narrower, do too.
        AppSizes.noteMainTabs(page, 1, "");
        compare(AppSizes.switchWidth, longer);
        AppSizes.noteMainTabs(page, 899, scan);
        compare(AppSizes.switchWidth, longer);
        AppSizes.noteMainTabs(page, 1, pattern);
        compare(AppSizes.switchWidth, before);
    }
    function test_the_sidebar_slides_data() {
        const rows = [];
        for (const width of [1400, 700])
            for (const left of [false, true])
                rows.push({
                    tag: `${width} ${left ? "left" : "right"}`,
                    width,
                    left
                });
        return rows;
    }
    function test_the_sidebar_slides(data) {
        const chosen = Preferences.sideBarSide;
        Preferences.sideBarSide = data.left ? "Left" : "Right";
        resize(data.width);
        AppState.showSideBar(true);
        settled();
        for (const shown of [false, true]) {
            const seen = record(() => mouseClick(button));
            const parts = seen.map(frame => frame.in);
            const between = parts.filter(part => part > 1 && part < side.width - 1);
            verify(between.length >= 2, `${between.length} frames on the way: ${parts}`);
            verify(rising(parts, shown ? 1 : -1), parts.join(" "));
            compare(changes(seen.map(frame => frame.width)), 0);
            compare(changes(seen.map(frame => frame.main)), 1, seen.map(frame => frame.main).join(" "));
            // The new width before the sidebar goes, or once it has come.
            for (const frame of seen.filter(frame => frame.in > 1 && frame.in < side.width - 1))
                compare(frame.main, window.width);
        }
        Preferences.sideBarSide = chosen;
        settled();
    }
    function test_a_second_press_turns_the_slide_round() {
        const time = EaStyle.Times.translationChange;
        EaStyle.Times.translationChange = 1500;
        InputPause.clock = () => 0;
        const seen = record(() => {
            mouseClick(button);
            tryVerify(() => AppState.sideIn > 0.2 && AppState.sideIn < 0.8);
            verify(AppState.moving, "the pause holds at the second press");
            mouseClick(button);
        });
        InputPause.clock = undefined;
        EaStyle.Times.translationChange = time;
        const parts = seen.map(frame => frame.in);
        const lowest = parts.indexOf(Math.min(...parts));
        verify(parts[lowest] > 0, parts.join(" "));
        verify(rising(parts.slice(0, lowest + 1), -1) && rising(parts.slice(lowest), 1), parts.join(" "));
        both();
    }
    function test_nothing_slides_without_animations() {
        const time = EaStyle.Times.translationChange;
        EaStyle.Times.translationChange = 0;
        for (const width of [1400, 700]) {
            resize(width);
            for (let press = 0; press < 2; ++press) {
                const parts = record(() => mouseClick(button)).map(frame => frame.in);
                verify(parts.every(part => part < 1 || part > side.width - 1), parts.join(" "));
            }
        }
        EaStyle.Times.translationChange = time;
    }
    // Every way to the other side slides, and a page or a resize never does.
    function test_who_asks_does_not_matter() {
        resize(700);
        const slides = seen => seen.some(frame => frame.in > 1 && frame.in < frame.width - 1);
        verify(slides(record(() => ask("side"))), "a tutorial's step");
        verify(slides(record(() => ask("main"))), "a step of the main view");
        ask("");
        verify(slides(record(() => AppState.reveal("side"))), "a link");
        frames = [];
        resize(1400);
        resize(700);
        wait(400);
        verify(!slides(frames), "a resize");
        frames = null;
    }
    // A slide slow enough to act in the middle of it.
    function halfway() {
        settled();
        EaStyle.Times.translationChange = 3000;
        mouseClick(button);
        tryVerify(() => AppState.sideIn > 0.3 && AppState.sideIn < 0.9 && AppState.slide.running);
    }
    function lands() {
        EaStyle.Times.translationChange = duration;
        settled();
    }
    property int duration: EaStyle.Times.translationChange
    // What reaches the app: a press or the wheel over each side, and the keys as shortcuts of its own have them.
    property int got: 0
    property int released: 0
    Component {
        id: probe

        MouseArea {
            anchors.fill: parent
            z: 1000
            acceptedButtons: Qt.AllButtons
            onPressed: ++test.got
            onReleased: ++test.released
            onWheel: ++test.got

            PointHandler {
                acceptedDevices: PointerDevice.Stylus
                acceptedPointerTypes: PointerDevice.Pen
                onActiveChanged: if (active)
                    ++test.got
            }
        }
    }
    Component {
        id: shortcuts

        Item {
            Shortcut {
                sequences: ["Right", "Ctrl+S"]
                context: Qt.ApplicationShortcut
                onActivated: ++test.got
                onActivatedAmbiguously: ++test.got
            }
        }
    }
    // The three movements: each begins by a press on its button, and is slow enough to act in it.
    readonly property var movements: ({
            "sidebar": () => button,
            "assistant": () => findChild(window, "assistant.toggle"),
            "tutorial": () => ItemLocator.findAnywhere(window, "statusBar.tutorial.next")
        })
    function startsMoving(movement, time) {
        settled();
        if (movement === "tutorial") {
            panel.begin({
                id: "fixture-moving",
                title: "Test what answers",
                steps: ["One", "Two", "Three", "Four"].map(text => ({
                            page: "experiment",
                            target: "",
                            files: false,
                            text: text
                        }))
            }, false);
            tryVerify(() => panel.opened && !AppState.cardMoving && !AppState.moving, 10000);
        }
        EaStyle.Times.translationChange = time ?? 1500;
        verify(!AppState.moving);
        mouseClick(movements[movement]());
        verify(AppState.moving);
    }
    function moved() {
        EaStyle.Times.translationChange = duration;
        AppState.movingLimit = 400;
        panel.stop();
        tryVerify(() => !panel.opened && !AppState.moving && !AppState.sheetMoving && !AppState.cardMoving, 10000);
        Preferences.assistantShown = false;
        settled();
        tryVerify(() => !AppState.sheetMoving, 10000);
    }
    // The one of several items of that name that is on the screen.
    function inSight(item, name) {
        if (!item.visible)
            return null;
        if (item.objectName === name) {
            const x = item.mapToItem(null, item.width / 2, 0).x;
            return x > 0 && x < window.width ? item : null;
        }
        for (const child of item.children) {
            const found = inSight(child, name);
            if (found)
                return found;
        }
        return null;
    }
    function movementRows() {
        return Object.keys(movements).filter(movement => movement !== "assistant" || ApplicationInfo.assistantBuilt && ApplicationInfo.assistantAvailable);
    }
    function test_nothing_answers_while_something_moves_data() {
        return movementRows().map(movement => ({
                    tag: movement
                }));
    }
    function test_nothing_answers_while_something_moves(data) {
        duration = EaStyle.Times.translationChange;
        AppState.open(AppState.Page.Experiment);
        const area = () => findChild(window.contentItem, "workflow.experiment.mainContent");
        // The page's own chart: another page's can still be in the window.
        tryVerify(() => area() !== null && inSight(area(), "chart.view.main") !== null && !Session.project.calculating, 30000);
        window.requestActivate();
        tryVerify(() => window.active);
        const strip = findChild(window.contentItem, "workflow.experiment.sidebarHost");
        const view = inSight(area(), "chart.view.main");
        const keys = shortcuts.createObject(window.contentItem);
        const middle = item => item.mapToItem(null, item.width / 2, item.height / 2);
        const actions = {
            "chart drag": () => {
                const at = middle(view);
                mousePress(window.contentItem, at.x, at.y);
                mouseMove(window.contentItem, at.x + 40, at.y + 30);
                mouseMove(window.contentItem, at.x + 90, at.y + 60);
                mouseRelease(window.contentItem, at.x + 90, at.y + 60);
            },
            "press": () => mouseClick(window.contentItem, middle(area()).x, middle(area()).y),
            "press in the sidebar": () => mouseClick(window.contentItem, window.width - 60, middle(strip).y),
            "right button": () => mouseClick(window.contentItem, middle(area()).x, middle(area()).y, Qt.RightButton),
            "pen": () => {
                TestPen.press(window.contentItem, middle(area()).x, middle(area()).y);
                TestPen.release(window.contentItem, middle(area()).x, middle(area()).y);
            },
            "wheel": () => mouseWheel(window.contentItem, middle(area()).x, middle(area()).y, 0, -120),
            "Tab": () => keyClick(Qt.Key_Tab),
            "Right": () => keyClick(Qt.Key_Right),
            "Ctrl+S": () => keyClick(Qt.Key_S, Qt.ControlModifier)
        };
        const zoom = () => String([view.axisX.min, view.axisX.max]);
        AppState.movingLimit = 60000;
        const answered = [];
        for (const name in actions) {
            const covers = name === "chart drag" ? [] : [probe.createObject(area()), probe.createObject(strip)];
            startsMoving(data.tag);
            const focus = window.activeFocusItem, step = panel.step, before = zoom();
            got = 0;
            actions[name]();
            verify(AppState.moving, "still on its way");
            if (got > 0 || window.activeFocusItem !== focus || panel.step !== step || zoom() !== before)
                answered.push(name);
            moved();
            AppState.showSideBar(true);
            settled();
            // A chart moves to another range with an animation.
            if (zoom() !== before && !answered.includes(name))
                answered.push(name);
            AppState.movingLimit = 60000;
            for (const cover of covers)
                cover.destroy();
        }
        AppState.movingLimit = 400;
        compare(answered.join(), "");
        // At rest each of them does something.
        window.contentItem.forceActiveFocus();
        for (const name in actions) {
            // The chart is under the sidebar, unless the main side shows.
            AppState.showSideBar(name !== "chart drag");
            settled();
            tryVerify(() => !AppState.moving);
            const covers = name === "chart drag" ? [] : [probe.createObject(area()), probe.createObject(strip)];
            const focus = window.activeFocusItem, before = zoom();
            got = 0;
            actions[name]();
            // Of two shortcuts for one key each has its turn.
            if (name === "Right" || name === "Ctrl+S")
                actions[name]();
            tryVerify(() => got > 0 || window.activeFocusItem !== focus || zoom() !== before, 5000, name);
            for (const cover of covers)
                cover.destroy();
        }
        keys.destroy();
        openStructure();
    }
    // 400 ms on the pause's own clock, however long the movement goes on.
    function test_the_pause_has_a_limit_data() {
        return test_nothing_answers_while_something_moves_data();
    }
    function test_the_pause_has_a_limit(data) {
        duration = EaStyle.Times.translationChange;
        const area = window.contentItem;
        const cover = probe.createObject(area);
        cover.visible = false;
        compare(AppState.movingLimit, 400);
        let time = 1000;
        InputPause.clock = () => time;
        startsMoving(data.tag, 4000);
        cover.visible = true;
        for (const [after, taken] of [[0, true], [399, true], [401, false]]) {
            time = 1000 + after;
            got = 0;
            mouseClick(area, window.width / 2, window.height / 2);
            compare(got, taken ? 0 : 1, `${after} ms`);
        }
        tryVerify(() => !AppState.moving);
        InputPause.clock = undefined;
        cover.destroy();
        AppState.changeContext();
        moved();
        AppState.showSideBar(true);
        settled();
    }
    // Only the button that started the movement answers during the pause.
    SignalSpy {
        id: answers
        signalName: "clicked"
    }
    function test_the_button_that_started_it_answers_data() {
        return movementRows().filter(movement => movement !== "tutorial").map(movement => ({
                    tag: movement
                }));
    }
    function test_the_button_that_started_it_answers(data) {
        duration = EaStyle.Times.translationChange;
        InputPause.clock = () => 0;
        startsMoving(data.tag, 4000);
        const other = movements[data.tag === "sidebar" ? "assistant" : "sidebar"]();
        for (const [pressed, times] of [[other, 0], [movements[data.tag](), 1]]) {
            answers.target = pressed;
            answers.clear();
            verify(AppState.moving);
            mouseClick(pressed);
            compare(answers.count, times, pressed.objectName);
        }
        answers.target = null;
        InputPause.clock = undefined;
        AppState.changeContext();
        moved();
        AppState.showSideBar(true);
        settled();
    }
    // Stop answers all the time, and a second press on Next goes no step further.
    function test_stop_answers_while_the_card_changes_data() {
        return [
            {
                tag: "button",
                stop: () => mouseClick(ItemLocator.findAnywhere(window, "statusBar.tutorial.stop"))
            },
            {
                tag: "Escape",
                stop: () => keyClick(Qt.Key_Escape)
            }
        ];
    }
    function test_stop_answers_while_the_card_changes(data) {
        duration = EaStyle.Times.translationChange;
        window.requestActivate();
        tryVerify(() => window.active);
        AppState.movingLimit = 60000;
        startsMoving("tutorial");
        const step = panel.step;
        mouseClick(movements["tutorial"]());
        compare(panel.step, step);
        verify(AppState.moving && panel.opened);
        window.contentItem.forceActiveFocus();
        data.stop();
        tryVerify(() => !panel.opened);
        verify(!AppState.moving);
        moved();
        tryVerify(() => panel.tutorial === null);
        openStructure();
    }
    // Stopped while its card changes, a tutorial with its own project gives the user's back and opens nothing after that.
    function test_a_stopped_tutorial_opens_no_page() {
        const mine = Session.project.name;
        panel.start({
            id: "fixture-stopped",
            title: "Test a stopped tutorial",
            project: "temporary",
            start: "aside",
            completion: ["discard", "keep"],
            steps: ["home", "structure", "home"].map(page => ({
                        page: page,
                        target: "",
                        files: false,
                        text: page
                    }))
        });
        tryVerify(() => panel.opened && !panel.settling && panel.opacity === 1, 10000);
        panel.forward();
        verify(panel.leaving);
        panel.stop();
        compare(Session.project.name, mine, "The user's project is back");
        const page = AppState.pageNow;
        tryVerify(() => panel.tutorial === null);
        wait(50);
        const after = AppState.pageNow;
        openStructure();
        compare(after, page, "The stopped tutorial's next step opens no page");
    }
    // A press from before the move ends as it began.
    function test_a_release_goes_where_its_press_went() {
        duration = EaStyle.Times.translationChange;
        const field = findChild(window, "assistant.toggle");
        const at = field.mapToItem(null, field.width / 2, field.height / 2);
        const other = Preferences.sideBarBeside;
        AppState.movingLimit = 60000;
        settled();
        EaStyle.Times.translationChange = 3000;
        mousePress(window.contentItem, at.x, at.y);
        verify(field.pressed);
        AppState.showSideBar(!other);
        verify(AppState.moving);
        mouseMove(window.contentItem, at.x, at.y + 200);
        mouseRelease(window.contentItem, at.x, at.y + 200);
        verify(!field.pressed);
        moved();
    }
    // Each button and each finger for itself, and whatever the app sends meanwhile.
    function test_presses_that_overlap_keep_their_own_release() {
        duration = EaStyle.Times.translationChange;
        const all = window.contentItem;
        const x = window.width / 2, y = window.height / 2;
        const cover = probe.createObject(all);
        AppState.movingLimit = 60000;
        settled();
        EaStyle.Times.translationChange = 3000;
        const moves = () => {
            AppState.showSideBar(!Preferences.sideBarBeside);
            verify(AppState.moving);
        };
        got = released = 0;
        mousePress(all, x, y, Qt.LeftButton);
        compare(got, 1);
        moves();
        mousePress(all, x, y, Qt.RightButton);
        compare(got, 1);
        mouseRelease(all, x, y, Qt.LeftButton);
        tryCompare(cover, "pressed", false);
        compare(released, 1);
        mouseRelease(all, x, y, Qt.RightButton);
        compare(released, 1);
        moved();
        settled();
        // The first finger holds from before, the second comes in the pause.
        got = released = 0;
        EaStyle.Times.translationChange = 3000;
        const fingers = touchEvent(all);
        fingers.press(1, all, x, y).commit();
        compare(got, 1);
        moves();
        fingers.stationary(1).press(2, all, x + 40, y).commit();
        compare(got, 1);
        fingers.release(1, all, x, y).stationary(2).commit();
        tryCompare(cover, "pressed", false);
        compare(released, 1);
        fingers.release(2, all, x + 40, y).commit();
        compare(released, 1);
        moved();
        settled();
        // All of it is forgotten: the next finger is a new press.
        fingers.press(1, all, x, y).commit();
        fingers.release(1, all, x, y).commit();
        compare(got, 2);
        cover.destroy();
    }
    function test_a_change_of_context_ends_every_movement_data() {
        return test_nothing_answers_while_something_moves_data();
    }
    function test_a_change_of_context_ends_every_movement(data) {
        duration = EaStyle.Times.translationChange;
        AppState.movingLimit = 60000;
        startsMoving(data.tag);
        window.width = 700;
        // The window system resizes the window a moment later; the movements themselves would take seconds.
        tryVerify(() => AppSizes.oneSide);
        verify(!AppState.moving);
        verify(!AppState.sideMoving && !AppState.sheetMoving);
        verify(!panel.leaving && !panel.fadingIn);
        if (data.tag === "assistant")
            compare(window.assistantPanel.opened, window.assistantPanelVisible);
        moved();
        resize(1400);
        openStructure();
    }
    function test_a_held_number_comes_back_once_the_sidebar_stands() {
        duration = EaStyle.Times.translationChange;
        window.requestActivate();
        tryVerify(() => window.active);
        const editor = openEditor();
        type("-");
        mouseClick(button);
        settled();
        verify(!editor.activeFocus);
        halfway();
        wait(100);
        verify(AppState.slide.running && !editor.activeFocus && !editor.visible, "not while it moves");
        lands();
        tryVerify(() => editor.activeFocus && editor.visible);
        compare(editor.text, "-");
        keyClick(Qt.Key_Escape);
    }
    // The change itself ends the slide, however long the window has drawn nothing.
    function test_a_change_of_context_ends_a_slide_data() {
        return [
            {
                tag: "page",
                act: () => AppState.open(AppState.Page.Experiment)
            },
            {
                tag: "breakpoint",
                act: () => resize(700)
            },
            {
                tag: "tutorial stopped",
                begin: () => ask("side"),
                act: () => AppState.tutorialRunning = false
            },
            {
                tag: "project",
                act: () => Session.closeProject()
            }
        ];
    }
    function test_a_change_of_context_ends_a_slide(data) {
        duration = EaStyle.Times.translationChange;
        for (const delay of [0, 600]) {
            resize(1400);
            data.begin?.();
            halfway();
            const until = Date.now() + delay;
            while (Date.now() < until) {}
            data.act();
            // Of a slide of 3 s, so nothing but the change has ended it.
            verify(!AppState.slide.running && !AppState.sideMoving, `at once: ${AppState.slid} ${AppState.sideShown}`);
            compare(AppState.sideStands, AppState.sideShown);
            compare(AppState.slid, AppState.sideShown ? 1 : 0);
            frames = [];
            wait(300);
            verify(frames.every(frame => frame.in < 1 || frame.in > frame.width - 1), frames.map(frame => frame.in).join(" "));
            frames = null;
            EaStyle.Times.translationChange = duration;
            if (data.tag === "page")
                openStructure();
            if (data.tag === "project") {
                verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
                openStructure();
            }
            ask("");
        }
    }
    // Together with the assistant only its sheet moves.
    function test_the_assistant_moves_alone() {
        press(button);
        alone(main, side);
        const robot = findChild(window, "assistant.toggle");
        for (let press = 0; press < 2; ++press) {
            const seen = record(() => mouseClick(robot));
            verify(seen.every(frame => frame.in < 1 || frame.in > frame.width - 1), seen.map(frame => frame.in).join(" "));
            verify(changes(seen.map(frame => frame.main)) <= 1);
            tryVerify(() => window.assistantPanelVisible === (press === 0));
        }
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
    // The slide moves by the time each frame took, 50 ms at most, and not in its first two frames: the main view takes
    // its new width in those. So its duration is the sum of its moving frames, however fast the machine draws.
    property real slideTime: 0
    property real longestFrame: 0
    Connections {
        target: AppState.slide
        function onTriggered() {
            if (AppState.slide.currentFrame < 2)
                return;
            const took = Math.min(AppState.slide.frameTime, 0.05) * 1000;
            test.slideTime += took;
            test.longestFrame = Math.max(test.longestFrame, took);
        }
    }
    // Presses the button; the slide starts, or turns round, once the press is handled.
    function pressForSlide(shown) {
        slideTime = 0;
        longestFrame = 0;
        mouseClick(button, button.width / 2, button.height / 2, Qt.LeftButton, Qt.NoModifier, 0);
        tryVerify(() => AppState.slidesIn === shown, 5000, "The press changes where the sidebar goes");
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
        // The page opened before may still be sliding in.
        tryVerify(() => main.mapToItem(window.contentItem, 0, 0).x === 0);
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
            pressForSlide(true);
            let opening = false, beganAt = null, drawn = 0;
            while (beganAt === null && drawn < 500) {
                const frame = sidebarFrame(frameTime);
                opening = opening || middle(frame);
                ++drawn;
                if (!AppState.slide.running && frame.visible && Math.abs(frame.x - openX) < 1)
                    beganAt = drawn;
                if (data.mode === "reverse" && slideTime >= duration / 2) {
                    verify(middle(frame), "The second press occurs while the sidebar is drawn between its endpoints");
                    pressForSlide(false);
                    const reversed = sidebarFrame(frameTime);
                    verify(reversed.visible && middle(reversed), "The first reversed frame is still between the same endpoints");
                    verify(sign * (reversed.x - frame.x) >= -1, "The first reversed frame stops moving toward the open position");
                    let turned = false;
                    for (let drawn = 0; AppState.slide.running && drawn < 500; ++drawn) {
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
            const cameIn = slideTime, slowestIn = longestFrame;
            const openedWidth = data.narrow ? 0 : window.width - sideWidth;
            const openWidths = drawnWidths;
            drawnWidths = [openedWidth];
            pressForSlide(false);
            let closing = false, closedAt = null;
            drawn = 0;
            while (closedAt === null && drawn < 500) {
                const frame = sidebarFrame(frameTime);
                closing = closing || middle(frame);
                ++drawn;
                if (!frame.visible)
                    closedAt = drawn;
            }
            verify(!side.visible, "The sidebar is gone after its closing transition");
            compare([opening, closing], [animated, animated], "Opening and closing draw intermediate positions only with animations enabled");
            if (animated)
                verify(cameIn >= duration - 0.5 && cameIn <= duration + slowestIn + 0.5,
                       "The sidebar reaches its open endpoint in the assistant's translation duration; observed " + cameIn);
            else
                compare(beganAt, 1, "With animations off the first drawn frame is already open");
            compare(openWidths.length, 2, "Opening changes the displayed main width exactly once");
            fuzzyCompare(openWidths[openWidths.length - 1], openedWidth, 0.5, "The main view is either full width, hidden, or beside the settled sidebar");

            if (animated)
                verify(slideTime >= duration - 0.5 && slideTime <= duration + longestFrame + 0.5,
                       "The sidebar is hidden in the assistant's translation duration; observed " + slideTime);
            else
                compare(closedAt, 1, "With animations off the first drawn frame is already closed");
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
        press(button);
        alone(side, main);
        // The choice of a small window is its own.
        resize(1400);
        both();
        resize(700);
        alone(side, main);
        press(button);
        alone(main, side);
    }
    function test_a_wide_window_hides_the_sidebar() {
        both();
        press(button);
        alone(main, side);
        verify(!Preferences.sideBarBeside);
        resize(800);
        alone(main, side);
        press(button);
        alone(side, main);
        resize(1400);
        alone(main, side);
        press(button);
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
    // The groups and the sidebar slide to their places first.
    function rests(item) {
        let last = "";
        tryVerify(() => {
            const now = String(item.mapToItem(null, 0, 0));
            const same = now === last;
            last = now;
            wait(150);
            return same;
        });
    }
    // The editor in the menu of a parameter's field, opened as a click on the field does.
    function openEditor() {
        const field = sideField("group.cell", "cell.length_a");
        rests(field);
        press(field);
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
                away: () => press(button)
            },
            {
                tag: "exponent by mouse",
                typed: "7e-",
                away: () => press(button)
            },
            {
                tag: "whole number by mouse",
                typed: "3.9",
                away: () => press(button)
            },
            {
                tag: "minus over a resize",
                typed: "-",
                wide: true,
                away: () => resize(800)
            },
            {
                tag: "minus over a long number",
                typed: "-",
                from: 3.891234567,
                away: () => press(button)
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
        openStructure();
        window.requestActivate();
        tryVerify(() => window.active);
        if (!data.wide) {
            resize(800);
            press(button);
            alone(side, main);
        }
        const given = Session.project.currentStructure.cell.lengthA.value;
        if (data.from)
            Session.project.currentStructure.cell.lengthA.value = data.from;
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
            press(button);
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
        Session.project.currentStructure.cell.lengthA.value = given;
    }
    // The menu comes back by itself just after the slide, maybe as the user presses on its field: the text stands in it,
    // whichever of the two is first.
    property var atTheEnd: null
    Connections {
        target: AppState
        function onMovingChanged() {
            if (!AppState.moving && test.atTheEnd !== null) {
                const act = test.atTheEnd;
                test.atTheEnd = null;
                act();
            }
        }
    }
    function test_a_press_on_its_field_keeps_the_text_data() {
        const rows = [];
        for (const [group, name] of [["group.cell", "cell.length_a"], ["group.atom_site_aniso", "atomSiteAdp.iso.0"]])
            for (const [when, later] of [["before the menu", -1], ["as the menu comes", 0], ["while it opens", 100], ["once it is open", 500]])
                rows.push({
                    tag: `${name}, ${when}`,
                    group: group,
                    name: name,
                    later: later,
                    twice: false
                });
        for (const [group, name] of [["group.cell", "cell.length_a"], ["group.atom_site_aniso", "atomSiteAdp.iso.0"]])
            for (const [when, later] of [["as the menu comes", 0], ["once it is open", 500]])
                rows.push({
                    tag: `${name}, a double click ${when}`,
                    group: group,
                    name: name,
                    later: later,
                    twice: true
                });
        return rows;
    }
    function test_a_press_on_its_field_keeps_the_text(data) {
        window.requestActivate();
        tryVerify(() => window.active);
        const field = sideField(data.group, data.name);
        rests(field);
        const before = field.item.value;
        const find = () => ItemLocator.findAnywhere(window, field.objectName + (data.group === "group.cell" ? ".menu.popup.value" : ".popup.value"));
        press(field);
        tryVerify(() => find()?.activeFocus ?? false);
        const editor = find();
        type("3.9e");
        press(button);
        settled();
        tryVerify(() => !side.visible && !editor.visible);
        let pressed = false;
        const begin = () => {
            pressed = true;
            mousePress(field, 20, field.height / 2);
        };
        if (data.later < 0)
            atTheEnd = begin;
        press(button);
        if (data.later >= 0) {
            tryVerify(() => editor.activeFocus);
            wait(data.later);
            begin();
        }
        tryVerify(() => pressed);
        wait(80);
        mouseRelease(field, 20, field.height / 2);
        if (data.twice) {
            // With the time of a hand between: what the first press and its release put off is done by then.
            wait(120);
            mousePress(field, 20, field.height / 2);
            wait(80);
            mouseRelease(field, 20, field.height / 2);
        }
        wait(Qt.styleHints.mouseDoubleClickInterval + 50);
        compare(editor.text, "3.9e");
        verify(editor.activeFocus && editor.visible);
        compare(field.item.value, before);
        // Typing goes on where it stopped, and the next press on the field takes the number as ever. A release after the
        // menu has closed opens it again.
        type("0");
        compare(editor.text, "3.9e0");
        mousePress(field, 20, field.height / 2);
        tryVerify(() => !editor.activeFocus && !editor.visible);
        compare(field.item.value, 3.9);
        mouseRelease(field, 20, field.height / 2);
        tryVerify(() => editor.activeFocus);
        field.item.value = before;
        tryVerify(() => {
            if (editor.visible)
                keyClick(Qt.Key_Escape);
            return !editor.visible;
        });
    }
    // What is typed over a long number stays, whether it is half a number or a shorter one.
    function test_text_typed_over_a_long_number_stays_data() {
        return [
            {
                tag: "half typed",
                typed: "7e-"
            },
            {
                tag: "the short number itself",
                typed: "0.0123457"
            },
            {
                tag: "another number",
                typed: "0.02345678"
            }
        ];
    }
    function test_text_typed_over_a_long_number_stays(data) {
        const analysis = Session.project.analysis;
        analysis.stopRule = "shift_su";
        analysis.shiftTolerance = 0.012345678;
        AppState.open(AppState.Page.Analysis);
        tryVerify(() => findChild(window.contentItem, "workflow.analysis.sidebarHost") !== null, 20000);
        const host = findChild(window.contentItem, "workflow.analysis.sidebarHost");
        resize(800);
        Preferences.sideBarInstead = true;
        tryVerify(() => host.visible);
        findChild(host, "sideBar.tab.extras").checked = true;
        tryVerify(() => findChild(host, "group.minimizer") !== null, 10000);
        findChild(host, "group.minimizer").collapsed = false;
        tryVerify(() => findChild(host, "minimizer.shiftTolerance")?.visible);
        const field = findChild(host, "minimizer.shiftTolerance");
        rests(field);
        // The tolerances of a fit show every digit also at rest; other numbers show six.
        compare(field.text, "0.012345678", "The tolerance shows every digit at rest");
        window.requestActivate();
        tryVerify(() => window.active);
        field.forceActiveFocus();
        tryCompare(field, "text", "0.012345678");
        field.selectAll();
        type(data.typed);
        press(button);
        tryVerify(() => !host.visible);
        verify(!field.activeFocus);
        wait(300);
        compare(field.text, data.typed);
        compare(analysis.shiftTolerance, 0.012345678);
        press(button);
        tryVerify(() => host.visible && field.activeFocus);
        compare(field.text, data.typed);
        // Out of sight again, a save takes it: a number becomes the value, half of one is refused.
        press(button);
        tryVerify(() => !host.visible);
        AppState.takeHeldTyping();
        const number = Number(data.typed);
        compare(analysis.shiftTolerance, isNaN(number) ? 0.012345678 : number);
        tryCompare(field, "text", isNaN(number) ? "0.012345678" : data.typed, 5000, "The tolerance kept shows every digit");
        openStructure();
    }
    function test_a_cell_being_typed_into_stays() {
        resize(800);
        press(button);
        alone(side, main);
        const field = sideField("group.atom_site", "atomSite.label.0");
        const before = Session.project.currentStructure.atomSites.text(0, "label");
        window.requestActivate();
        tryVerify(() => window.active);
        field.forceActiveFocus();
        field.selectAll();
        type("la9");
        press(button);
        alone(main, side);
        compare(Session.project.currentStructure.atomSites.text(0, "label"), before);
        press(button);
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
        press(button);
        compare(button.Accessible.name, "Show the sidebar");
        resize(800);
        compare(button.Accessible.name, "Show the sidebar");
        press(button);
        compare(button.Accessible.name, "Show the main view");
    }
    // A chart rests while its side is not shown, on the tab it had.
    function test_the_main_view_rests_while_hidden() {
        resize(800);
        const view = AppState.mainView;
        tryVerify(() => view.drawn);
        const tab = view.tabIndex;
        press(button);
        alone(side, main);
        verify(!view.drawn && view.shown);
        press(button);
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
        press(button);
        alone(table, plot);
        AppState.reveal("main");
        alone(plot, table);
        // It is the user's switch: the window keeps it, and the other choice is not touched.
        verify(!Preferences.sideBarInstead && Preferences.sideBarBeside);
        resize(1400);
        resize(800);
        alone(plot, table);
        press(button);
        alone(table, plot);
        // The robot takes nothing back where there is no assistant to show; an open one waits for its click.
        const robot = findChild(window, "assistant.toggle");
        if (ApplicationInfo.assistantBuilt && ApplicationInfo.assistantAvailable) {
            openAssistant();
            AppState.reveal("main");
            alone(plot, table);
            lit(robot, false);
            press(robot);
            lit(robot, true);
            tryVerify(() => window.assistantPanelVisible);
            press(robot);
            lit(robot, false);
        } else {
            AppState.reveal("main");
            alone(plot, table);
            press(robot);
            const note = findChild(window, "assistant.desktopOnly");
            tryVerify(() => note.opened);
            alone(plot, table);
            note.close();
            tryVerify(() => !note.visible);
        }
        alone(plot, table);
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
        // The status bar is on neither side: the user's choice is back.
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
        press(button);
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
        press(robot);
        lit(robot, true);
        lit(button, false);
        compare(robot.fontIcon, "ed:assistant");
        press(button);
        lit(robot, false);
        lit(button, true);
        both();
        resize(800);
        alone(main, side);
        press(robot);
        lit(robot, true);
        lit(button, false);
        tryVerify(() => !main.visible);
        press(robot);
        lit(robot, false);
        alone(main, side);
        press(robot);
        lit(robot, true);
        press(button);
        lit(robot, false);
        alone(side, main);
    }
    function openAssistant() {
        const robot = findChild(window, "assistant.toggle");
        press(robot);
        lit(robot, true);
        tryVerify(() => window.assistantPanelVisible);
        return robot;
    }
    // The sidebar can be used: nothing lies over it, and its button says so.
    function sideFree() {
        tryVerify(() => side.visible && !window.assistantPanelVisible);
        lit(button, true);
        verify(window.assistantPanelShown);
    }
    function test_a_step_in_the_sidebar_moves_the_assistant_data() {
        return [
            {
                tag: "small",
                width: 800
            },
            {
                tag: "wide",
                width: 1400
            }
        ];
    }
    function test_a_step_in_the_sidebar_moves_the_assistant(data) {
        if (!ApplicationInfo.assistantBuilt || !ApplicationInfo.assistantAvailable)
            skip("the assistant is not available here");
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
                }), step("group.cell"), step("mainArea.tab.structure")]
        }, false);
        tryVerify(() => panel.opened && !panel.settling, 10000);
        resize(data.width);
        window.requestActivate();
        tryVerify(() => window.active);
        const robot = findChild(window, "assistant.toggle");
        // A small window keeps the step's main view; the second click is for the assistant.
        press(robot);
        if (AppState.assistantAway)
            press(robot);
        tryVerify(() => window.assistantPanelVisible);
        panel.next();
        sideFree();
        tryVerify(() => !panel.settling, 10000);
        openEditor();
        keyClick(Qt.Key_Escape);
        // The user may still open it over the step, for that step.
        press(robot);
        tryVerify(() => window.assistantPanelVisible);
        lit(robot, true);
        panel.next();
        sideFree();
        tryVerify(() => !panel.settling, 10000);
        panel.stop();
        tryVerify(() => !panel.opened && window.assistantPanelVisible);
        lit(robot, true);
        press(robot);
        lit(robot, false);
    }
    // A step asks for its side only while it is the one shown: not after a step about neither side, nor a step without
    // a control, nor its tutorial's end, nor for the next tutorial.
    function test_a_step_asks_until_its_end_data() {
        return [
            {
                tag: "status bar, small",
                width: 800,
                next: "statusBar.structures"
            },
            {
                tag: "status bar, wide",
                width: 1400,
                next: "statusBar.structures"
            },
            {
                tag: "no control, small",
                width: 800,
                next: ""
            },
            {
                tag: "no control, wide",
                width: 1400,
                next: ""
            },
            {
                tag: "closed",
                width: 800,
                end: () => panel.stop()
            },
            {
                tag: "another tutorial",
                width: 800,
                closes: true,
                end: () => {
                    panel.stop();
                    begin([""]);
                }
            },
            {
                tag: "resized",
                width: 1400,
                end: () => {
                    resize(800);
                    alone(side, main);
                    panel.stop();
                }
            }
        ];
    }
    function begin(targets) {
        panel.begin({
            id: "fixture-small-windows",
            title: "Both sides",
            steps: targets.map(target => Object.assign({
                    page: "structure",
                    target: target,
                    files: false,
                    text: "Look at this."
                }, target.startsWith("cell.") ? {
                    tab: "basic"
                } : {}))
        }, false);
        tryVerify(() => panel.opened && !panel.settling, 10000);
    }
    function test_a_step_asks_until_its_end(data) {
        const chat = ApplicationInfo.assistantBuilt && ApplicationInfo.assistantAvailable;
        resize(data.width);
        // A wide window's sidebar is hidden, so that only the step shows it.
        if (data.width === 1400)
            press(button);
        begin(["mainArea.tab.structure", "cell.length_a", data.next ?? ""]);
        const robot = findChild(window, "assistant.toggle");
        if (chat) {
            press(robot);
            tryVerify(() => window.assistantPanelShown);
        }
        panel.next();
        tryCompare(AppState, "askedSide", "side");
        tryVerify(() => side.visible && !window.assistantPanelVisible);
        tryVerify(() => !panel.settling, 10000);
        if (data.end)
            data.end();
        else
            panel.next();
        tryCompare(AppState, "askedSide", "");
        // Starting a tutorial closes the assistant.
        if (chat && !data.closes) {
            tryVerify(() => window.assistantPanelVisible);
            lit(robot, true);
            press(robot);
            lit(robot, false);
        }
        alone(main, side);
        panel.stop();
        tryVerify(() => !panel.opened);
    }
    function refuseText() {
        rests(findChild(side, "sideBar.tab.text"));
        press(findChild(side, "sideBar.tab.text"));
        tryVerify(() => findChild(side, "text.view")?.visible ?? false, 10000);
        const view = findChild(side, "text.view");
        const before = view.text;
        view.insert(0, "x");
        tryVerify(() => AppState.textEdit !== null);
        const settle = () => view.text = before;
        return settle;
    }
    // A refused text asks until it is settled or gone, in a window of any width.
    function test_a_refused_text_asks_until_its_end_data() {
        return [
            {
                tag: "small to wide",
                widths: [800, 1400]
            },
            {
                tag: "wide to small",
                widths: [1400, 800]
            },
            {
                tag: "project closed",
                widths: [800],
                closed: true
            }
        ];
    }
    function test_a_refused_text_asks_until_its_end(data) {
        const chat = ApplicationInfo.assistantBuilt && ApplicationInfo.assistantAvailable;
        const free = () => tryVerify(() => side.visible && !window.assistantPanelVisible && AppState.sideUsable);
        const settle = refuseText();
        const robot = chat ? openAssistant() : null;
        resize(data.widths[0]);
        AppState.textEdit.stayRequested();
        free();
        if (data.closed) {
            verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
            openStructure();
        } else {
            resize(data.widths[1]);
            wait(300);
            free();
            settle();
        }
        tryVerify(() => AppState.textEdit === null);
        tryCompare(AppState, "askedSide", "");
        if (chat) {
            tryVerify(() => window.assistantPanelVisible);
            press(robot);
            lit(robot, false);
        }
        resize(1400);
        both();
        press(findChild(side, "sideBar.tab.basic"));
    }
    // The user's switch answers a refused text; another refusal asks again.
    function test_the_switch_answers_a_refused_text() {
        const settle = refuseText();
        resize(800);
        AppState.textEdit.stayRequested();
        alone(side, main);
        press(button);
        alone(main, side);
        AppState.textEdit.stayRequested();
        alone(side, main);
        settle();
        tryVerify(() => AppState.textEdit === null);
        alone(main, side);
        resize(1400);
        both();
        press(findChild(side, "sideBar.tab.basic"));
    }
    // The refusal goes with the text it was about: the next edit in the same tab asks for nothing.
    function test_a_new_text_asks_for_nothing_data() {
        return [
            {
                tag: "small",
                width: 800
            },
            {
                tag: "wide",
                width: 1400
            }
        ];
    }
    function test_a_new_text_asks_for_nothing(data) {
        const settle = refuseText();
        resize(data.width);
        AppState.textEdit.stayRequested();
        tryCompare(AppState, "askedSide", "side");
        settle();
        tryVerify(() => AppState.textEdit === null);
        compare(AppState.askedSide, "");
        if (data.width === 1400)
            press(button);
        alone(main, side);
        const seen = [];
        const note = () => seen.push(AppState.askedSide);
        AppState.askedSideChanged.connect(note);
        findChild(side, "text.view").insert(0, "y");
        tryVerify(() => AppState.textEdit !== null);
        wait(300);
        AppState.askedSideChanged.disconnect(note);
        compare(seen.length, 0);
        alone(main, side);
        settle();
        tryVerify(() => AppState.textEdit === null);
        resize(1400);
        Preferences.sideBarBeside = true;
        both();
        press(findChild(side, "sideBar.tab.basic"));
    }
    // A step asks for the side its control stands on, not for that of a tab it opens on the way.
    function test_a_step_with_a_tab_and_a_control_in_the_app_bar_data() {
        return [
            {
                tag: "small",
                width: 800
            },
            {
                tag: "wide",
                width: 1400
            }
        ];
    }
    function test_a_step_with_a_tab_and_a_control_in_the_app_bar(data) {
        resize(data.width);
        if (data.width === 1400)
            press(button);
        alone(main, side);
        const tab = findChild(side, "sideBar.tab.extras");
        verify(!tab.checked);
        panel.begin({
            id: "fixture-small-windows",
            title: "A control in the app bar",
            steps: [
                {
                    page: "structure",
                    tab: "extras",
                    target: "appBar.tab.experiment",
                    files: false,
                    text: "Look at this."
                }
            ]
        }, false);
        tryVerify(() => panel.opened && !panel.settling, 10000);
        compare(AppState.askedSide, "");
        alone(main, side);
        verify(tab.checked);
        panel.stop();
        tryVerify(() => !panel.opened);
        resize(1400);
        Preferences.sideBarBeside = true;
        both();
        press(findChild(side, "sideBar.tab.basic"));
    }
    // A text the Text tab refused is shown though the assistant is open, which is back once the text is settled.
    function test_a_refused_text_moves_the_assistant() {
        if (!ApplicationInfo.assistantBuilt || !ApplicationInfo.assistantAvailable)
            skip("the assistant is not available here");
        resize(800);
        press(button);
        alone(side, main);
        rests(findChild(side, "sideBar.tab.text"));
        press(findChild(side, "sideBar.tab.text"));
        tryVerify(() => findChild(side, "text.view")?.visible ?? false, 10000);
        const view = findChild(side, "text.view");
        const before = view.text;
        view.insert(0, "x");
        tryVerify(() => AppState.textEdit !== null);
        const robot = openAssistant();
        AppState.textEdit.stayRequested();
        sideFree();
        view.text = before;
        tryVerify(() => AppState.textEdit === null);
        tryVerify(() => window.assistantPanelVisible);
        lit(robot, true);
        // A click on the robot brings it back too.
        view.insert(0, "x");
        tryVerify(() => AppState.textEdit !== null);
        AppState.textEdit.stayRequested();
        sideFree();
        press(robot);
        tryVerify(() => window.assistantPanelVisible);
        lit(robot, true);
        press(robot);
        lit(robot, false);
        view.text = before;
        tryVerify(() => AppState.textEdit === null);
        press(findChild(side, "sideBar.tab.basic"));
    }
    // While the assistant works with the controls the button changes nothing, also with the chat open.
    function test_the_actions_lock_the_button() {
        if (!ApplicationInfo.assistantBuilt || !ApplicationInfo.assistantAvailable)
            skip("the assistant is not available here");
        const robot = openAssistant();
        const acts = AppState.assistantActs;
        AppState.assistantActs = true;
        verify(button.lent);
        press(button);
        verify(window.assistantPanelShown);
        AppState.assistantActs = acts;
        verify(!button.lent);
        press(robot);
        lit(robot, false);
    }
    // Contents is in the sidebar: it has its boxes though the report's main view was never shown.
    function test_report_opens_in_the_sidebar() {
        resize(800);
        Preferences.sideBarInstead = true;
        AppState.open(AppState.Page.Report);
        const boxes = () => ItemLocator.findAnywhere(window, "report.contents.charts");
        const preview = () => findChild(window, "report.preview");
        for (const again of [false, true]) {
            if (again)
                verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
            AppState.open(AppState.Page.Report);
            tryVerify(() => preview() !== null, 20000);
            tryVerify(() => boxes()?.visible ?? false, 20000, "Contents lists the report's parts");
            verify(!AppState.mainShown && !preview().drawn && preview().liveModel === null, "the preview rests");
        }
        openStructure();
        alone(side, main);
    }
    // A step about the main view is seen with the assistant open; the assistant comes back after it.
    function test_a_step_goes_before_the_open_assistant() {
        const robot = findChild(window, "assistant.toggle");
        if (!ApplicationInfo.assistantBuilt || !ApplicationInfo.assistantAvailable)
            skip("the assistant is not available here");
        resize(800);
        press(robot);
        tryVerify(() => side.visible && !main.visible);
        lit(robot, true);
        ask("main");
        alone(main, side);
        lit(robot, false);
        verify(window.assistantPanelShown);
        tryVerify(() => !window.assistantPanelVisible);
        press(robot);
        lit(robot, true);
        tryVerify(() => window.assistantPanelVisible && !main.visible);
        // Opened during the step, it waits for the step's end.
        press(robot);
        ask("main");
        alone(main, side);
        press(robot);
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
        press(robot);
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
        press(robot);
        lit(robot, true);
        wait(600);
        verify(!editor.activeFocus);
        compare(editor.text, "-");
        press(robot);
        lit(robot, false);
        tryVerify(() => editor.activeFocus);
        wait(600);
        verify(editor.activeFocus);
        compare(editor.text, "-");
        keyClick(Qt.Key_Escape);
        compare(Session.project.currentStructure.cell.lengthA.value, before);
    }
    // An assistant that opens or closes by itself leaves what is being typed alone.
    Component {
        id: textField
        TextInput {
            objectName: "typedElsewhere"
            x: 20
            y: 20
            z: 1000
            width: 100
            height: 30
        }
    }
    function test_the_assistant_by_itself_leaves_typing_data() {
        return [
            {
                tag: "sidebar, wide",
                width: 1400
            },
            {
                tag: "sidebar, small",
                width: 800
            },
            {
                tag: "main view, wide",
                width: 1400,
                inMain: true
            },
            {
                tag: "main view, small",
                width: 800,
                inMain: true
            },
        ];
    }
    function test_the_assistant_by_itself_leaves_typing(data) {
        if (!ApplicationInfo.assistantBuilt || !ApplicationInfo.assistantAvailable)
            skip("the assistant is not available here");
        openStructure();
        window.requestActivate();
        tryVerify(() => window.active);
        resize(data.width);
        if (data.width === 800 && !data.inMain) {
            press(button);
            alone(side, main);
        }
        const length = Session.project.currentStructure.cell.lengthA;
        const before = length.value;
        const editor = data.inMain ? textField.createObject(main) : openEditor();
        if (data.inMain)
            editor.forceActiveFocus();
        type("4.");
        Preferences.assistantShown = true;
        type("1");
        tryVerify(() => AppState.assistantInFront && !AppState.moving);
        wait(300);
        type("2");
        compare(editor.text, "4.12");
        verify(editor.activeFocus);
        Preferences.assistantShown = false;
        type("3");
        tryVerify(() => !AppState.assistantLeaves && !AppState.moving);
        wait(300);
        type("4");
        compare(editor.text, "4.1234");
        verify(editor.activeFocus && editor.visible);
        compare(length.value, before);
        if (data.inMain)
            editor.destroy();
        else
            keyClick(Qt.Key_Escape);
    }
    // Both windows, half a number and what can never be one.
    function typedRows() {
        const rows = [];
        for (const width of [1400, 800])
            for (const typed of ["4.", "-"])
                rows.push({
                    tag: `${typed} at ${width}`,
                    width: width,
                    typed: typed
                });
        return rows;
    }
    // The cell length's editor in a window of that width, with that text in it.
    function typesLength(data) {
        if (!ApplicationInfo.assistantBuilt || !ApplicationInfo.assistantAvailable)
            skip("the assistant is not available here");
        // A project opened again just before builds the page anew.
        tryVerify(() => {
            openStructure();
            return findChild(side, "group.cell") !== null;
        }, 20000);
        window.requestActivate();
        tryVerify(() => window.active);
        resize(data.width);
        if (data.width === 800) {
            press(button);
            alone(side, main);
        }
        const editor = openEditor();
        type(data.typed);
        compare(editor.text, data.typed);
        return editor;
    }
    function assistantStands(shown) {
        tryVerify(() => AppState.assistantInFront === shown && !AppState.assistantLeaves && !AppState.moving);
        wait(300);
    }
    function isBack(editor, text) {
        tryVerify(() => editor.activeFocus && editor.visible);
        wait(300);
        verify(editor.activeFocus);
        compare(editor.text, text);
    }
    function test_going_into_the_assistant_enters_nothing_data() {
        return typedRows();
    }
    function test_going_into_the_assistant_enters_nothing(data) {
        const editor = typesLength(data);
        const length = Session.project.currentStructure.cell.lengthA;
        const before = length.value;
        Preferences.assistantShown = true;
        assistantStands(true);
        const message = textField.createObject(window.assistantPanel.contentItem);
        mouseClick(message);
        tryVerify(() => message.activeFocus);
        type("hello");
        wait(300);
        compare(message.text, "hello");
        compare(length.value, before);
        compare(editor.text, data.typed);
        // Another page and back: still held.
        AppState.open(AppState.Page.Experiment);
        wait(300);
        compare(length.value, before);
        AppState.open(AppState.Page.Structure);
        assistantStands(true);
        press(findChild(window, "assistant.toggle"));
        isBack(editor, data.typed);
        compare(length.value, before);
        message.destroy();
        keyClick(Qt.Key_Escape);
        compare(length.value, before);
    }
    // What is written to the assistant as it closes by itself stays there, and goes into no field.
    function test_a_message_stays_as_the_assistant_closes_data() {
        return typedRows();
    }
    function test_a_message_stays_as_the_assistant_closes(data) {
        const editor = typesLength(data);
        const length = Session.project.currentStructure.cell.lengthA;
        const before = length.value;
        Preferences.assistantShown = true;
        assistantStands(true);
        const message = textField.createObject(window.assistantPanel.contentItem);
        mouseClick(message);
        tryVerify(() => message.activeFocus);
        type("hel");
        Preferences.assistantShown = false;
        type("7");
        assistantStands(false);
        type("8");
        verify(message.text.startsWith("hel"));
        compare(editor.text, data.typed);
        verify(!editor.activeFocus);
        compare(length.value, before);
        // A click brings the cell's text back.
        mouseClick(window.contentItem, window.width / 2, window.height - 3);
        isBack(editor, data.typed);
        message.destroy();
        keyClick(Qt.Key_Escape);
        compare(length.value, before);
    }
    // The assistant's own steps take the keyboard from the field; the one used before it does not get it.
    function test_the_steps_give_the_right_field_back_data() {
        return typedRows();
    }
    function test_the_steps_give_the_right_field_back(data) {
        openStructure();
        if (data.width === 1400) {
            const label = sideField("group.atom_site", "atomSite.label.0");
            rests(label);
            label.forceActiveFocus();
        }
        const sites = Session.project.currentStructure.atomSites;
        const name = sites.text(0, "label");
        const editor = typesLength(data);
        const length = Session.project.currentStructure.cell.lengthA;
        const before = length.value;
        const acts = AppState.assistantActs;
        AppState.assistantActs = true;
        wait(400);
        type("9");
        AppState.assistantActs = acts;
        isBack(editor, data.typed);
        type("5");
        compare(editor.text, data.typed + "5");
        keyClick(Qt.Key_Escape);
        compare(length.value, before);
        compare(sites.text(0, "label"), name);
    }
    // A save takes a held text only out of sight, and over no value that changed meanwhile.
    function test_a_save_takes_no_surprise_data() {
        return typedRows();
    }
    function test_a_save_takes_no_surprise(data) {
        const editor = typesLength(data);
        const length = Session.project.currentStructure.cell.lengthA;
        const before = length.value;
        const robot = findChild(window, "assistant.toggle");
        press(robot);
        assistantStands(true);
        // As a fit, an Undo or the assistant would.
        length.value = 3.5;
        window.finishTyping();
        compare(length.value, 3.5);
        const other = textField.createObject(window.contentItem);
        mouseClick(other);
        tryVerify(() => other.activeFocus);
        length.value = before;
        Preferences.assistantShown = false;
        assistantStands(false);
        // In sight the cell shows its value, not the text.
        verify(!editor.activeFocus);
        window.finishTyping();
        compare(length.value, before);
        other.destroy();
        isBack(editor, data.typed);
        // Out of sight and unchanged.
        press(robot);
        assistantStands(true);
        window.finishTyping();
        compare(length.value, data.typed === "4." ? 4 : before);
        press(robot);
        assistantStands(false);
        length.value = before;
    }
    // By hand a tenth of a second lies between a press and its release.
    function slowClick(item) {
        tryVerify(() => !AppState.moving);
        mousePress(item);
        wait(150);
        mouseRelease(item);
    }
    // A length held, the assistant closed again and the user in the occupancy's menu: the length's cell shows its value.
    function typesOccupancy(data, typed) {
        const editor = typesLength(data);
        press(findChild(window, "assistant.toggle"));
        assistantStands(true);
        const other = textField.createObject(window.contentItem);
        mouseClick(other);
        tryVerify(() => other.activeFocus);
        Preferences.assistantShown = false;
        assistantStands(false);
        const cell = sideField("group.atom_site", "atomSite.occupancy.3");
        rests(cell);
        mouseClick(cell);
        tryVerify(() => window.activeFocusItem?.objectName === "atomSite.occupancy.3.popup.value");
        other.visible = false;
        other.destroy();
        type(typed);
        verify(!editor.activeFocus);
        return editor;
    }
    function test_a_slow_press_on_save_data() {
        return typedRows();
    }
    function test_a_slow_press_on_save(data) {
        const copy = TestFiles.copyFolder(ApplicationInfo.localPath(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project/structures"))) + "-saved";
        // The save waits while the pattern is calculated.
        Session.saveAs(TestFiles.url(copy));
        tryVerify(() => Session.project.path === copy && !Session.project.saving && !Session.project.modified, 20000);
        const stored = () => TestFiles.readText(copy + "/structures/lbco.edi");
        const editor = typesOccupancy(data, "0.4");
        const length = Session.project.currentStructure.cell.lengthA;
        const save = findChild(window, "appBar.button.save");
        // Something to save already, so that the button answers the press.
        Session.project.currentStructure.atomSites.setText(1, "label", "Ba9");
        tryVerify(() => save.enabled);
        slowClick(save);
        tryVerify(() => !Session.project.saving && !Session.project.modified, 20000);
        compare(length.value, 3.88);
        verify(/^_cell\.length_a 3\.88\b/m.test(stored()), stored());
        verify(/^Ba9 /m.test(stored()), stored());
        isBack(editor, data.typed);
        compare(length.value, 3.88);
        keyClick(Qt.Key_Escape);
        Session.project.currentStructure.atomSites.setText(1, "label", "Ba");
    }
    // The second menu closes under the press and gave the focus back to where the first one had been opened.
    function test_a_press_outlasts_the_menu_it_closes() {
        const copy = TestFiles.copyFolder(ApplicationInfo.localPath(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project/structures"))) + "-saved";
        Session.saveAs(TestFiles.url(copy));
        tryVerify(() => Session.project.path === copy && !Session.project.saving && !Session.project.modified, 20000);
        const save = findChild(window, "appBar.button.save");
        openEditor();
        type("3.9");
        const cell = sideField("group.atom_site", "atomSite.occupancy.3");
        rests(cell);
        mouseClick(cell);
        tryVerify(() => window.activeFocusItem?.objectName === "atomSite.occupancy.3.popup.value");
        type("0.4");
        tryVerify(() => save.enabled);
        mousePress(save);
        tryVerify(() => !ItemLocator.findAnywhere(window, "atomSite.occupancy.3.popup.value"));
        verify(save.pressed);
        mouseRelease(save);
        tryVerify(() => !Session.project.saving && !Session.project.modified, 20000);
        const saved = TestFiles.readText(copy + "/structures/lbco.edi");
        verify(/^_cell\.length_a 3\.9\b/m.test(saved));
        verify(/^O .* 0\.4 /m.test(saved), saved);
        Session.project.currentStructure.cell.lengthA.value = 3.88;
    }
    // Tab starts at the window's first control while the menu fades: the focus still goes back to the field.
    function test_tab_after_a_menu_stays_at_its_field_data() {
        return [
            {
                tag: "Tab",
                key: Qt.Key_Tab
            },
            {
                tag: "Shift+Tab",
                key: Qt.Key_Backtab
            }
        ];
    }
    function test_tab_after_a_menu_stays_at_its_field(data) {
        const cell = sideField("group.atom_site", "atomSite.occupancy.3");
        rests(cell);
        cell.forceActiveFocus(Qt.TabFocusReason);
        const before = window.activeFocusItem;
        keyClick(Qt.Key_Return);
        tryVerify(() => window.activeFocusItem?.objectName === "atomSite.occupancy.3.popup.value");
        keyClick(Qt.Key_Escape);  // ends the entry
        wait(300);
        keyClick(Qt.Key_Escape);
        keyClick(data.key);
        tryVerify(() => !ItemLocator.findAnywhere(window, "atomSite.occupancy.3.popup.value"));
        wait(300);
        compare(`${window.activeFocusItem}`, `${before}`);
    }
    function test_a_press_outlasts_the_list_it_closes() {
        sideField("group.atom_site", "atomSite.occupancy.3");
        const box = findChild(side, "atomSite.wyckoffLetter.0");
        rests(box);
        mouseClick(box);
        tryVerify(() => box.popup.opened);
        const save = findChild(window, "appBar.button.save");
        Session.project.currentStructure.atomSites.setText(1, "label", "Ba9");
        tryVerify(() => save.enabled);
        mousePress(save);
        tryVerify(() => !box.popup.visible);
        verify(save.pressed);
        // Beside the button, so that nothing is saved into the fixture.
        mouseMove(window.contentItem, 300, 700);
        mouseRelease(window.contentItem, 300, 700);
        Session.project.currentStructure.atomSites.setText(1, "label", "Ba");
    }
    function test_a_slow_press_on_another_cell_data() {
        return typedRows();
    }
    function test_a_slow_press_on_another_cell(data) {
        const editor = typesOccupancy(data, "0.4");
        const length = Session.project.currentStructure.cell.lengthA;
        const before = length.value;
        const first = findChild(side, "atomSite.occupancy.3").item;
        const next = findChild(side, "atomSite.occupancy.0");
        const values = [first.value, next.item.value];
        slowClick(next);
        tryVerify(() => window.activeFocusItem?.objectName === "atomSite.occupancy.0.popup.value");
        wait(400);
        type("0.6");
        verify(!editor.activeFocus);
        compare(length.value, before);
        compare(first.value, 0.4);
        keyClick(Qt.Key_Return);
        tryCompare(next.item, "value", 0.6);
        // Once that one is left.
        isBack(editor, data.typed);
        compare(length.value, before);
        keyClick(Qt.Key_Escape);
        first.value = values[0];
        next.item.value = values[1];
    }
    // Released beside the button, or with a release that never comes, a press does nothing and the text is back.
    function test_a_press_that_comes_to_nothing_data() {
        const rows = [];
        for (const width of [1400, 800])
            for (const end of ["beside", "lost", "cancelled"])
                rows.push({
                    tag: `${end} at ${width}`,
                    width: width,
                    typed: "4.",
                    end: end
                });
        return rows;
    }
    function test_a_press_that_comes_to_nothing(data) {
        const editor = typesLength(data);
        const length = Session.project.currentStructure.cell.lengthA;
        const before = length.value;
        const robot = findChild(window, "assistant.toggle");
        tryVerify(() => !AppState.moving);
        const finger = data.end === "cancelled" ? touchEvent(robot) : null;
        if (finger)
            finger.press(1, robot).commit();
        else
            mousePress(robot);
        wait(300);
        verify(!editor.activeFocus);
        if (finger) {
            verify(TestPress.cancelTouch(window));
        } else {
            mouseMove(window.contentItem, 200, window.height - 5, -1, Qt.LeftButton);
            if (data.end === "lost")
                TestPress.comeBackReleased(window, 205, window.height - 5);
            else
                mouseRelease(window.contentItem, 200, window.height - 5);
        }
        isBack(editor, data.typed);
        verify(!window.assistantPanelShown);
        compare(length.value, before);
        // Qt's own test keeps what is down.
        if (data.end === "lost")
            mouseRelease(window.contentItem, 200, window.height - 5);
        wait(50);
        type("5");
        compare(editor.text, "4.5");
        keyClick(Qt.Key_Escape);
        compare(length.value, before);
    }
    // The field that has the keyboard under the assistant: a save takes it as well, but not over another value.
    function test_a_save_under_the_assistant_data() {
        return typedRows();
    }
    function test_a_save_under_the_assistant(data) {
        const editor = typesLength(data);
        const length = Session.project.currentStructure.cell.lengthA;
        const before = length.value;
        Preferences.assistantShown = true;
        assistantStands(true);
        length.value = 3.5;
        window.finishTyping();
        compare(length.value, 3.5);
        compare(editor.text, data.typed);
        length.value = before;
        window.finishTyping();
        compare(length.value, data.typed === "4." ? 4 : before);
        // And the next one again.
        wait(50);
        editor.selectAll();
        type("4.2");
        window.finishTyping();
        compare(length.value, 4.2);
        Preferences.assistantShown = false;
        assistantStands(false);
        keyClick(Qt.Key_Escape);
        length.value = before;
    }
    function test_typing_elsewhere_is_not_interrupted_data() {
        return [
            {
                tag: "closed, wide",
                width: 1400,
                closed: true
            },
            {
                tag: "opened by itself, wide",
                width: 1400
            },
            {
                tag: "opened by itself, small",
                width: 800
            },
            {
                tag: "opened by the user, wide",
                width: 1400,
                user: true
            },
            {
                tag: "opened by the user, small",
                width: 800,
                user: true
            },
        ];
    }
    function test_typing_elsewhere_is_not_interrupted(data) {
        const robot = findChild(window, "assistant.toggle");
        if (!ApplicationInfo.assistantBuilt || !ApplicationInfo.assistantAvailable)
            skip("the assistant is not available here");
        openStructure();
        window.requestActivate();
        tryVerify(() => window.active);
        resize(data.width);
        if (data.width === 800) {
            press(button);
            alone(side, main);
        }
        const length = Session.project.currentStructure.cell.lengthA;
        const before = length.value;
        const editor = openEditor();
        type("4.");
        if (data.user)
            press(robot);
        else
            Preferences.assistantShown = !data.closed;
        tryVerify(() => AppState.assistantInFront === !data.closed && !AppState.moving);
        wait(300);
        const other = textField.createObject(window.contentItem);
        mouseClick(other);
        tryVerify(() => other.activeFocus);
        type("7");
        Preferences.assistantShown = false;
        type("8");
        tryVerify(() => !AppState.assistantLeaves && !AppState.moving);
        wait(300);
        type("9");
        compare(other.text, "789");
        verify(other.activeFocus && !editor.activeFocus);
        mouseClick(other);
        wait(100);
        type("0");
        compare(other.text, "7890");
        other.destroy();
        // Held, the first text is back once the other field is left.
        if (data.user) {
            tryVerify(() => editor.activeFocus && editor.visible);
            compare(editor.text, "4.");
            type("5");
            keyClick(Qt.Key_Return);
            tryCompare(length, "value", 4.5);
            Session.project.undo();
        } else if (!data.closed) {
            // Left for a field in sight while the assistant covered it.
            tryVerify(() => editor.activeFocus && editor.visible);
            keyClick(Qt.Key_Escape);
        } else {
            tryCompare(length, "value", 4);
            Session.project.undo();
        }
        compare(length.value, before);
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
        // The charts are as wide as the report's page, which follows the window a little later.
        tryVerify(() => Math.abs(preview.width - 800) < 1, 10000);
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
        verify(drawn[0].equals(drawn[1]), "the saved chart is the same with the sidebar shown");
        AppState.open(AppState.Page.Structure);
    }
}
