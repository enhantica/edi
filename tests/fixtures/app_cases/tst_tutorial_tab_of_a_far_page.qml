// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtTest

import edi.app

// A tab or a group that a tutorial step opens by itself, where the step's page slides in first.
TestCase {
    name: "TutorialStepOpens"
    when: windowShown

    property var window: null
    property var panel: null
    // The list the pages lie in. It slides slowly here: the step always comes while its page is outside the window.
    readonly property var pagesList: window?.pageLoaders[0].SwipeView.view.contentItem
    readonly property int slideTime: 1000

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
        tryVerify(() => button("report", "basic") !== null && Session.project.readyForEdit(), 60000);
    }

    function init() {
        pagesList.highlightMoveDuration = slideTime;
    }

    function cleanup() {
        if (panel.opened)
            panel.stop();
        tryVerify(() => !panel.visible && panel.tutorial === null);
        pagesList.highlightMoveDuration = 0;
        window.width = 1440;
        tryCompare(AppSizes, "oneSide", false);
        for (const page of ["structure", "analysis", "report"])
            button(page, "basic").click();
        AppState.open(AppState.Page.Home);
        tryCompare(window, "pagesSlide", false);
    }

    function cleanupTestCase() {
        Session.closeProject();
        window?.destroy();
    }

    // A sidebar tab's button on one page: every page has tabs of the same names.
    function button(page, tab): var {
        const host = ItemLocator.findAnywhere(window, `workflow.${page}.sidebarHost`);
        return host && host.parent ? ItemLocator.findUnder(host.parent, `sideBar.tab.${tab}`) : null;
    }
    function current(page): string {
        const bar = button(page, "basic").T.TabBar.tabBar;
        return bar.itemAt(bar.currentIndex).objectName;
    }
    function step(page, target, more = {}): var {
        return Object.assign({
            title: target || page,
            text: "A step of the test.",
            page: page,
            target: target
        }, more);
    }
    readonly property var home: step("home", "appBar.tab.home")
    readonly property var text: step("report", "sideBar.tab.text", {
        open: true
    })
    function begin(steps) {
        panel.begin({
            id: "test-far",
            title: "Test",
            steps: steps
        }, false);
        tryVerify(() => panel.opened && !panel.settling, 10000);
    }
    // The card has gone and the step's page is on its way.
    function awaitSlide() {
        tryVerify(() => window.pagesSlide, 5000, "the page never slid");
    }
    function settled() {
        tryVerify(() => !panel.settling && !window.pagesSlide, 15000);
    }

    function test_opens_a_tab_of_a_far_page_data() {
        return [
            {
                tag: "its own tab",
                steps: [home, text],
                page: "report",
                tab: "text",
                back: false,
                width: 1440
            },
            {
                tag: "its own tab, by Back",
                steps: [text, home],
                page: "report",
                tab: "text",
                back: true,
                width: 1440
            },
            {
                tag: "its own tab, small window",
                steps: [home, text],
                page: "report",
                tab: "text",
                back: false,
                width: 700
            },
            {
                tag: "the tab of its control",
                steps: [home, step("analysis", "group.shownParameters", {
                        tab: "settings"
                    })],
                page: "analysis",
                tab: "settings",
                back: false,
                width: 1440
            },
            {
                tag: "the tab of its control, small window",
                steps: [home, step("analysis", "group.shownParameters", {
                        tab: "settings"
                    })],
                page: "analysis",
                tab: "settings",
                back: false,
                width: 700
            }
        ];
    }
    function test_opens_a_tab_of_a_far_page(data) {
        window.width = data.width;
        tryCompare(AppSizes, "oneSide", data.width < 1000);
        begin(data.steps);
        if (data.back) {
            panel.forward();
            settled();
            button(data.page, "basic").T.TabBar.tabBar.currentIndex = 0;
            compare(panel.step, 1);
            compare(current(data.page), "sideBar.tab.basic");
            panel.back();
        } else {
            panel.forward();
        }
        settled();
        compare(panel.step, data.back ? 0 : 1);
        compare(current(data.page), `sideBar.tab.${data.tab}`);
        verify(panel.placedTarget !== null && ItemLocator.shown(panel.placedTarget));
    }

    function test_opens_a_folded_group_of_a_far_page() {
        const host = ItemLocator.findAnywhere(window, "workflow.analysis.sidebarHost").parent;
        const group = ItemLocator.findUnder(host, "group.shownParameters");
        verify(group);
        group.collapsed = true;
        begin([home, step("analysis", "group.shownParameters", {
                tab: "settings"
            })]);
        panel.forward();
        settled();
        compare(current("analysis"), "sideBar.tab.settings");
        verify(!group.collapsed);
    }

    // Opened at once by pages that do not slide.
    function test_opens_a_tab_without_animations() {
        pagesList.highlightMoveDuration = 0;
        begin([home, text]);
        panel.forward();
        settled();
        compare(current("report"), "sideBar.tab.text");
    }

    // Nothing opens late: the step was left while its page was on the way.
    function test_a_step_left_on_the_way_opens_nothing_data() {
        return [
            {
                tag: "Next",
                leave: () => panel.forward()
            },
            {
                tag: "Back",
                leave: () => panel.back()
            },
            {
                tag: "Stop",
                leave: () => panel.stop()
            },
            {
                tag: "another page",
                leave: () => AppState.open(AppState.Page.Structure)
            }
        ];
    }
    function test_a_step_left_on_the_way_opens_nothing(data) {
        begin([home, text, step("structure", "sideBar.tab.extras", {
                open: true
            })]);
        panel.forward();
        awaitSlide();
        compare(current("report"), "sideBar.tab.basic");
        data.leave();
        tryVerify(() => !window.pagesSlide && (!panel.opened || !panel.settling), 15000);
        wait(500);
        compare(current("report"), "sideBar.tab.basic");
        if (data.tag === "Next")
            compare(current("structure"), "sideBar.tab.extras");
    }

    function test_a_tab_chosen_on_the_way_stays() {
        begin([home, text]);
        panel.forward();
        awaitSlide();
        // After the step has looked at the page for the first time.
        wait(0);
        button("report", "info").click();
        settled();
        wait(500);
        compare(current("report"), "sideBar.tab.info");
    }
}
