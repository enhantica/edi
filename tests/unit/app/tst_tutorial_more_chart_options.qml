// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app

// In a narrow window a chart toolbar moves controls into More chart options. A tutorial step on such a control opens
// them, points at the control there and closes them with the step (ADR-0120, point 3). The targets are those of
// lessons 3.8, 5.4 and 6.1.
TestCase {
    name: "TutorialMoreChartOptions"
    when: windowShown

    property var window: null
    property var panel: null
    property real wide: 0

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
        tryVerify(() => !Session.project.calculating, 30000);
        AppState.open(AppState.Page.Experiment);
        tryVerify(() => shownToolbar() !== null, 20000);
        wide = shownToolbar().rightEdge;
    }

    function cleanup() {
        panel.stop();
        tryVerify(() => !panel.opened);
        shownToolbar().rightEdge = wide;
        tryVerify(() => shownToolbar().overflow.length === 0);
    }

    function cleanupTestCase() {
        Session.closeProject();
        window?.destroy();
    }

    function shownToolbar() {
        return ItemLocator.find(window, "chart.toolbar");
    }
    function moved(name) {
        return shownToolbar()?.overflow.some(control => control.objectName === name) ?? false;
    }
    // Less room for the row until the control has left it.
    function narrow(name) {
        const toolbar = shownToolbar();
        for (let edge = wide; edge > 0 && !moved(name); edge -= 25) {
            toolbar.rightEdge = edge;
            wait(20);
        }
        verify(moved(name), `${name} moves into More chart options`);
    }
    function begin(target, check) {
        panel.begin({
            id: "fixture-more-chart-options",
            title: "Test a control in More chart options",
            completion: [],
            steps: [
                {
                    page: "experiment",
                    title: "Read",
                    text: "Read this note.",
                    target: ""
                },
                {
                    page: "experiment",
                    title: "Use the control",
                    text: "Use the control.",
                    target: target,
                    check: check
                },
                {
                    page: "experiment",
                    title: "Go on",
                    text: "Continue the lesson.",
                    target: ""
                }
            ]
        }, false);
        tryVerify(() => panel.opened);
        panel.forward();
        compare(panel.step, 1);
    }

    function test_a_step_opens_more_chart_options_data() {
        return [
            {
                tag: "chart.toolbar.structureCurves"
            },
            {
                tag: "chart.toolbar.xaxis"
            },
            {
                tag: "chart.toolbar.reset"
            }
        ];
    }
    function test_a_step_opens_more_chart_options(data) {
        const name = data.tag;
        narrow(name);
        begin(name, "");
        tryVerify(() => panel.placedTarget?.objectName === name + ".overflow", 5000, `the card points at ${name} in More chart options`);
        verify(ItemLocator.shown(panel.placedTarget));
        verify(panel.side !== "", "with its arrow");
        panel.forward();
        compare(panel.step, 2);
        tryVerify(() => !ItemLocator.find(window, name + ".overflow"), 3000, "they close with the step");
    }

    // Closed by the user, they stay closed: the card points at the button that opens them, and Next still does the step.
    function test_b_closed_by_the_user() {
        const name = "chart.toolbar.xaxis";
        narrow(name);
        const box = shownToolbar().overflow.find(control => control.objectName === name);
        const before = box.currentIndex;
        const other = box.textAt(before === 0 ? 1 : 0);
        begin(name, `pick:${name}=${other}`);
        tryVerify(() => panel.placedTarget?.objectName === name + ".overflow", 5000);
        shownToolbar().closeTutorialControl();
        tryVerify(() => panel.placedTarget?.objectName === "chart.toolbar.more", 3000);
        wait(600);
        verify(!ItemLocator.find(window, name + ".overflow"));
        compare(panel.step, 1);
        panel.forward();
        tryCompare(panel, "step", 2);
        compare(box.textAt(box.currentIndex), other);
        verify(!ItemLocator.find(window, name + ".overflow"));
        box.activated(before);
    }
}
