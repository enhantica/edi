// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// A tutorial's card in the lessons' own steps on a view: where it is drawn, it lies neither over a bar, the tabs nor over
// the data its step names, also once it was dragged, the window resized, the other side shown or another page opened. What
// it covers is worked out here, from the rectangles drawn, never asked of the panel.
TestCase {
    id: test

    name: "TutorialCardStaysClear"
    when: windowShown

    property var window: null
    property var panel: null

    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        window.width = 1440;
        window.height = 900;
        window.visible = true;
        panel = findChild(window, "tutorialPanel");
        verify(panel);
        openExample("pd-neut-cwl_lbco-hrpt");
    }
    function openExample(name) {
        verify(Session.openProject(Qt.resolvedUrl(`../../../docs/user/cli/${name}/project`)), Session.lastError);
        tryVerify(() => !Session.project.calculating && Session.project.readyForEdit(), 60000);
        // The pages are built one after another.
        tryVerify(() => named("appBar.tab.report")[0].enabled, 60000);
    }
    function cleanupTestCase() {
        Session.closeProject();
        window?.destroy();
    }
    function cleanup() {
        panel.stop();
        tryVerify(() => panel.tutorial === null);
        Preferences.sideBarInstead = false;
    }

    // The part of an item in the window; for a chart's pane, of its plot area. Null where nothing of it is drawn.
    function drawn(item) {
        if (!item)
            return null;
        const inner = item.plotArea ?? Qt.rect(0, 0, item.width, item.height);
        const at = item.mapToItem(null, inner.x, inner.y), end = item.mapToItem(null, inner.x + inner.width, inner.y + inner.height);
        let left = Math.max(0, at.x), top = Math.max(0, at.y), right = Math.min(window.width, end.x), bottom = Math.min(window.height, end.y);
        for (let up = item; up; up = up.parent) {
            if (!up.visible || up.opacity === 0)
                return null;
            if (!up.clip)
                continue;
            const from = up.mapToItem(null, 0, 0);
            left = Math.max(left, from.x);
            top = Math.max(top, from.y);
            right = Math.min(right, from.x + up.width);
            bottom = Math.min(bottom, from.y + up.height);
        }
        return right - left > 1 && bottom - top > 1 ? Qt.rect(left, top, right - left, bottom - top) : null;
    }
    function meet(a, b) {
        return a.x + 0.5 < b.x + b.width && b.x + 0.5 < a.x + a.width && a.y + 0.5 < b.y + b.height && b.y + 0.5 < a.y + a.height;
    }
    // Every item of that name with a part in the window.
    function named(name) {
        const found = [];
        const walk = item => {
            if (item.objectName === name && drawn(item))
                found.push(item);
            for (const child of item.children)
                walk(child);
        };
        // The card is not in the window's content but over it.
        walk(panel.parent.parent);
        return found;
    }
    function card() {
        return Qt.rect(panel.x, panel.y, panel.width, panel.height);
    }
    // What the card as it is drawn now covers of these, or how it is not drawn whole; "" for nothing.
    function fault(names) {
        const at = card(), faults = [];
        if (!panel.opened || panel.opacity < 1)
            return "the card is not drawn";
        // Its ground is painted there: just inside its four corners.
        const shot = grabImage(window.contentItem);
        for (const [x, y] of [[at.x + 9, at.y + 5], [at.x + at.width - 9, at.y + 5], [at.x + 9, at.y + at.height - 5], [at.x + at.width - 9, at.y + at.height - 5]]) {
            if (x < 0 || y < 0 || x >= window.width || y >= window.height)
                faults.push(`a corner at ${Math.round(x)}, ${Math.round(y)} is outside the window`);
            else if (!Qt.colorEqual(shot.pixel(Math.round(x), Math.round(y)), panel.fill))
                faults.push(`no card is painted at ${Math.round(x)}, ${Math.round(y)}`);
        }
        for (const name of names) {
            for (const item of named(name)) {
                if (meet(at, drawn(item)))
                    faults.push(`it covers ${name}`);
            }
        }
        return faults.join("; ");
    }
    // The text between the card's title and its buttons, which scrolls where the card is too low for it.
    function scroller() {
        return findChild(panel.contentItem, "tutorial.scroll");
    }
    // A card lower than its text shows a scroll bar beside it, painted in the card's padding; any other card shows none.
    function verifyShowsMore(state) {
        const scroll = scroller(), at = card();
        const thumb = drawn(findChild(panel.contentItem, "tutorial.scrollBar")?.contentItem ?? null);
        if (scroll.contentHeight <= scroll.height + 1) {
            verify(!thumb, `${state}: a scroll bar with nothing to scroll`);
            return;
        }
        verify(thumb, `${state}: the text goes on and no scroll bar says so`);
        const x = thumb.x + thumb.width / 2, y = thumb.y + thumb.height / 2, text = drawn(findChild(scroll, "tutorial.text"));
        verify(!Qt.colorEqual(grabImage(window.contentItem).pixel(Math.round(x), Math.round(y)), panel.fill), `${state}: no scroll bar is painted at ${x}, ${y}`);
        verify(thumb.x + thumb.width <= at.x + at.width && thumb.y >= at.y && thumb.y + thumb.height <= at.y + at.height, `${state}: ${thumb} in ${at}`);
        verify(!text || !meet(text, thumb), `${state}: the scroll bar lies over the text`);
    }
    // The line asking for a larger window is on the card as it first stands, whole and not scrolled to.
    function verifyAsks(state) {
        const label = named("tutorial.targetHelp")[0] ?? null, at = card();
        verify(label && label.text.includes("larger"), `${state}: the card does not ask for a larger window`);
        const line = drawn(label);
        compare(scroller().contentY, 0);
        verify(line.height >= label.contentHeight - 0.5, `${state}: ${line.height} of the line's ${label.contentHeight} are in sight`);
        verify(line.x >= at.x && line.y >= at.y && line.x + line.width <= at.x + at.width && line.y + line.height <= at.y + at.height, `${state}: ${line} in ${at}`);
    }
    // The title and the buttons are on the card as it first stands, and still there, unmoved, with its text scrolled to the
    // end as with the wheel. At least two lines of the text show at a time.
    function verifyStands(state, buttons = ["tutorial.stop", "tutorial.next"]) {
        const scroll = scroller(), at = card(), lines = named("tutorial.text")[0];
        const places = () => ["tutorial.title", "tutorial.progress", ...buttons].map(name => {
                const one = drawn(findChild(panel.contentItem, name));
                verify(one && one.y >= at.y && one.y + one.height <= at.y + at.height, `${state}: ${name} is not on the card`);
                verify(one.height >= findChild(panel.contentItem, name).height - 0.5, `${state}: ${name} is cut`);
                return `${name} ${one}`;
            }).join("; ");
        const before = places();
        verify(scroll.height >= Math.min(scroll.contentHeight, 2 * lines.font.pixelSize) - 0.5, `${state}: ${scroll.height} px of text in sight`);
        for (let i = 0; i < 60 && !scroll.atYEnd; ++i) {
            mouseWheel(window.contentItem, at.x + at.width / 2, scroll.mapToItem(null, 0, scroll.height / 2).y, 0, -120);
            wait(20);
        }
        tryVerify(() => scroll.atYEnd, 2000, state);
        compare(places(), before, state);
        scroll.contentY = 0;
    }

    // `names`: the data each step's text names, written down here from the text. `fills`: its view fills a small window and
    // has no selector or toolbar to stand over that the step does not read, which leaves the card no room.
    function test_a_step_data() {
        const steps = [["interface", "Pattern chart", ["chart.view.main", "chart.view.bragg", "chart.view.residual"], "mainArea.tab.pattern"], ["interface", "Structure view", ["structure.view.plot"], "mainArea.tab.structure"], ["lesson-1.3", "Read the structure block", ["text.view"], "sideBar.tab.text"], ["lesson-3.4", "Preview the HTML report", ["report.preview"], "sideBar.tab.basic"], ["lesson-3.7", "Read the difference trace", ["chart.view.main", "chart.view.residual"], "mainArea.tab.pattern"], ["lesson-3.10", "Compare the fitted pattern", ["chart.view.main", "chart.view.residual"], "mainArea.tab.pattern"]];
        const rows = [];
        for (const [id, title, names, tab] of steps) {
            for (const size of [Qt.size(1440, 900), Qt.size(360, 640), Qt.size(360, 600)])
                rows.push({
                    tag: `${id}, ${title}, ${size.width}x${size.height}`,
                    id,
                    title,
                    names,
                    tab,
                    fills: size.width < 400 && !names.includes("chart.view.main"),
                    // The difference is the chart's lowest part: in this height it is too low to read.
                    low: title === "Read the difference trace" && size.height === 600,
                    size
                });
        }
        return rows;
    }
    function step(row) {
        const all = ApplicationInfo.tutorials().find(entry => entry.id === row.id);
        verify(all, row.id);
        const found = all.steps.find(entry => entry.title === row.title && entry.kind !== "introduction");
        verify(found, row.title);
        return found;
    }
    // Until the page, its sides and the card have stood still for a second.
    function settle() {
        const seen = () => {
            const pane = AppState.mainView?.pane ?? null, at = pane ? pane.mapToItem(null, 0, 0) : Qt.point(0, 0);
            return [window.contentItem.width, window.contentItem.height, at.x, at.y, pane?.width, pane?.height, panel.x, panel.y, panel.width, panel.height, panel.opacity, panel.settling, panel.revealing, AppState.sideMoving].join();
        };
        let last = "", since = Date.now();
        const from = since;
        while (Date.now() - since < 1000 && Date.now() - from < 20000) {
            wait(50);
            // A card on its way can stand still for longer than a second.
            if (panel.settling || seen() !== last) {
                last = seen();
                since = Date.now();
            }
        }
    }
    function begin(shown) {
        panel.begin({
            id: "clear",
            title: "Clear",
            start: "",
            completion: ["keep"],
            steps: [shown]
        }, false);
        settle();
    }
    function resize(size) {
        window.width = size.width;
        window.height = size.height;
        settle();
    }
    function drag(dx, dy) {
        const grip = named("tutorial.grip")[0];
        verify(grip);
        mousePress(grip, grip.width / 2, grip.height / 2);
        for (let i = 1; i <= 8; ++i)
            mouseMove(grip, grip.width / 2 + dx * i / 8, grip.height / 2 + dy * i / 8);
        mouseRelease(grip, grip.width / 2, grip.height / 2);
        wait(500);
    }

    function test_a_step(row) {
        const shown = step(row);
        const check = (state, fills) => {
            compare(fault(row.names), "", state);
            for (const name of row.names)
                verify(named(name).some(item => name.endsWith("bragg") || drawn(item).height >= 40), `${state}: ${name} cannot be read`);
            const wrong = fault(["appBar", "statusBar", row.tab]);
            // Nothing between the bars is free there: the card stands over a bar and asks for a larger window (ADR-0120).
            if (fills) {
                verifyAsks(state);
                verify(wrong !== "", `${state}: a card clear of the bars asks for a larger window`);
            } else {
                if (row.low && window.height === row.size.height)
                    verifyAsks(state);
                else
                    compare(panel.targetHelp, "", state);
                compare(wrong, "", state);
            }
            // The program's own check, which the walk of the lessons asks, allows the card inside its view. A part of a view
            // keeps its own frame, to which an arrow belongs.
            if (window.width < 400 && !fills && row.names[0] === shown.target)
                compare(panel.coverageProblem(), "", state);
            verifyShowsMore(state);
            verifyStands(state);
        };
        resize(row.size);
        begin(shown);
        check("begun", row.fills);
        for (const [dx, dy] of [[0, -700], [0, 700], [-1200, 0], [1200, -300]]) {
            drag(dx, dy);
            check(`dragged by ${dx}, ${dy}`, row.fills);
        }
        resize(row.size.width < 400 ? Qt.size(1440, 900) : Qt.size(1000, 700));
        check("resized once dragged", false);
        resize(row.size);
        check("sized back", row.fills);
    }

    // Why Next waits is below the text: a card too low for both scrolls to it.
    function test_the_reason_of_a_wait_is_in_sight() {
        resize(Qt.size(360, 640));
        begin(Object.assign({}, step({
            id: "lesson-3.10",
            title: "Compare the fitted pattern"
        }), {
            check: "files-saved"
        }));
        const reason = findChild(panel.contentItem, "tutorial.waiting"), scroll = scroller();
        verify(!reason.visible);
        verify(scroll.contentHeight > scroll.height + 1);
        panel.waitStep = panel.step;
        panel.updateWait();
        tryVerify(() => reason.visible);
        settle();
        const line = drawn(reason), room = drawn(scroll);
        verify(line && line.y >= room.y - 0.5 && line.y + line.height <= room.y + room.height + 0.5, `${line} in ${room}`);
    }

    // The checks here see a card put over the data, and a card left alone does not move or change its size.
    SignalSpy {
        id: moves
    }
    function test_a_covered_chart_is_seen() {
        resize(Qt.size(1440, 900));
        begin(step({
            id: "lesson-3.7",
            title: "Read the difference trace"
        }));
        for (const signalName of ["xChanged", "yChanged", "widthChanged", "heightChanged"]) {
            moves.target = panel;
            moves.signalName = signalName;
            moves.clear();
            wait(1200);
            compare(moves.count, 0, signalName);
        }
        compare(fault(["chart.view.main"]), "");
        const chart = drawn(named("chart.view.main")[0]);
        panel.x = chart.x + 20;
        panel.y = chart.y + 20;
        wait(100);
        compare(fault(["chart.view.main"]), "it covers chart.view.main");
        panel.x = Qt.binding(() => panel.cardOrigin.x);
        panel.y = Qt.binding(() => panel.cardOrigin.y);
    }

    // One side at a time: the step's view comes back by itself when the window shrinks, whatever side was chosen before.
    function test_the_view_stays_when_the_window_shrinks_data() {
        return [
            {
                tag: "Structure view",
                id: "interface",
                title: "Structure view"
            },
            {
                tag: "Pattern chart",
                id: "interface",
                title: "Pattern chart"
            },
            {
                tag: "the difference",
                id: "lesson-3.7",
                title: "Read the difference trace"
            }
        ];
    }
    function test_the_view_stays_when_the_window_shrinks(row) {
        const shown = step(row);
        resize(Qt.size(1440, 900));
        Preferences.sideBarInstead = true;
        begin(shown);
        resize(Qt.size(360, 640));
        verify(AppSizes.oneSide);
        verify(named(shown.target).length > 0, "the step's view is not in the window");
        verify(panel.outlineBox.visible);
        // The user's own switch goes before the step, and back. The card can still lie over that button (test_a_step).
        const turn = findChild(window, "appBar.button.sideBar");
        turn.clicked();
        settle();
        compare(named(shown.target).length, 0);
        verify(!panel.outlineBox.visible);
        turn.clicked();
        settle();
        verify(named(shown.target).length > 0);
        verify(panel.outlineBox.visible);
    }

    // A view of the same name on another page, or on another tab of the page, is not the one the step is about.
    function test_elsewhere_there_is_no_frame_data() {
        const rows = [["Structure view, on Analysis", "interface", "Structure view", "analysis", "mainArea.tab.structure", "mainArea.tab.structure"], ["Structure view, on Pattern", "interface", "Structure view", "structure", "mainArea.tab.pattern", "mainArea.tab.structure"], ["Pattern chart, on Experiment", "interface", "Pattern chart", "experiment", "mainArea.tab.pattern", "mainArea.tab.pattern"], ["Text of Structure, on Experiment", "lesson-1.3", "Read the structure block", "experiment", "sideBar.tab.text", "sideBar.tab.text"], ["Text of Structure, on Project", "lesson-1.3", "Read the structure block", "project", "sideBar.tab.text", "sideBar.tab.text"], ["Text of Structure, on Main", "lesson-1.3", "Read the structure block", "structure", "sideBar.tab.basic", "sideBar.tab.text"]];
        return rows.map(([tag, id, title, page, tab, home]) => ({
                    tag,
                    id,
                    title,
                    page,
                    tab,
                    home
                }));
    }
    function open(page, tab) {
        mouseClick(named(`appBar.tab.${page}`)[0]);
        settle();
        mouseClick(named(tab)[0]);
        settle();
    }
    function test_elsewhere_there_is_no_frame(row) {
        const shown = step(row);
        resize(Qt.size(1440, 900));
        begin(shown);
        verify(panel.outlineBox.visible);
        open(row.page, row.tab);
        if (row.page !== shown.page) {
            verify(named(shown.target).length > 0, "that page has a view of the same name");
            verify(panel.targetHelp.startsWith("Open the "), panel.targetHelp);
        }
        verify(!panel.outlineBox.visible, "the frame is around another view");
        compare(fault(["appBar", "statusBar"]), "");
        // The page is not changed for the learner, and the frame is back with the step's own view.
        compare(named(row.tab).length, 1);
        open(shown.page, row.home);
        verify(panel.outlineBox.visible);
        compare(panel.targetHelp, "");
        compare(fault([shown.target, "appBar", "statusBar", row.home]), "");
    }

    // Pattern and Meas vs calc of a single crystal are one chart. Without a tab of its own a step is on the page's first one.
    function test_a_chart_of_two_tabs_data() {
        return [
            {
                tag: "Meas vs calc",
                mainTab: "mainArea.tab.measCalc",
                home: "mainArea.tab.measCalc",
                other: "mainArea.tab.pattern"
            },
            {
                tag: "no tab named",
                mainTab: "",
                home: "mainArea.tab.pattern",
                other: "mainArea.tab.measCalc"
            }
        ];
    }
    function test_a_chart_of_two_tabs(row) {
        resize(Qt.size(1440, 900));
        openExample("sc-neut-cwl_tb2ti2o7-heidi");
        begin({
            title: "One chart",
            text: "Look at the points.",
            page: "analysis",
            target: "singleCrystal.points",
            mainTab: row.mainTab
        });
        verify(panel.outlineBox.visible);
        mouseClick(named(row.other)[0]);
        settle();
        verify(!panel.outlineBox.visible, "the frame is on the other tab");
        mouseClick(named(row.home)[0]);
        settle();
        verify(panel.outlineBox.visible);
        panel.stop();
        openExample("pd-neut-cwl_lbco-hrpt");
    }

    function sizes() {
        return [Qt.size(360, 640), Qt.size(360, 600), Qt.size(1440, 900)].map(size => ({
                    tag: `${size.width}x${size.height}`,
                    size
                }));
    }
    function verifyInside(state) {
        const at = card();
        verify(at.x >= 0 && at.y >= 0 && at.x + at.width <= window.width && at.y + at.height <= window.height, `${state} ${at}`);
        compare(fault([]), "", state);
    }
    function test_the_introduction_fits_data() {
        return sizes();
    }
    function test_the_introduction_fits(row) {
        resize(row.size);
        const introduced = ApplicationInfo.tutorials().filter(entry => entry.steps[0].kind === "introduction");
        verify(introduced.length > 0);
        for (const one of introduced) {
            panel.start(one);
            tryVerify(() => panel.opened && panel.opacity === 1, 5000);
            wait(200);
            verifyInside(one.id);
            verifyStands(one.id, ["tutorial.close", "tutorial.start"]);
            mouseClick(findChild(panel.contentItem, "tutorial.close"));
            tryVerify(() => panel.tutorial === null);
        }
    }

    // The last card, which offers to keep the project, with a text longer than the window.
    function test_the_last_card_fits_data() {
        return sizes();
    }
    function test_the_last_card_fits(row) {
        resize(row.size);
        for (const long of [false, true]) {
            panel.begin({
                id: "last",
                title: "Last",
                start: "",
                completion: ["keep"],
                steps: [
                    {
                        title: "The end",
                        text: "This is the last step. ".repeat(long ? 200 : 1),
                        page: "project",
                        target: ""
                    }
                ]
            }, true);
            settle();
            verifyInside("the last card");
            compare(fault(["appBar", "statusBar"]), "");
            compare(scroller().contentHeight > scroller().height + 1, long);
            verifyShowsMore("the last card");
            verifyStands("the last card", ["tutorial.discard", "tutorial.keep"]);
            const scroll = scroller();
            scroll.contentY = scroll.contentHeight - scroll.height;
            wait(50);
            findChild(panel.contentItem, "tutorial.keep").clicked();
            tryVerify(() => panel.tutorial === null);
            verify(Session.hasProject);
        }
    }
}
