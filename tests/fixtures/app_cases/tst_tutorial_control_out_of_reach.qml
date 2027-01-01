// SPDX-License-Identifier: BSD-3-Clause
import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtTest

import edi.app

// A tutorial step whose control the user's own clicks have put out of reach: on another tab of Preferences, in a folded
// group, or taken away by the choice of a later step.
TestCase {
    name: "TutorialControlOutOfReach"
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
        verify(Session.openProject(ExampleRoots.fixedUrl("pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
        tryVerify(() => Session.project.readyForEdit(), 30000);
        AppState.open(AppState.Page.Experiment);
        tryVerify(() => item("group.experiments") !== null && !window.pagesSlide, 30000);
    }

    function cleanup() {
        if (panel.opened)
            panel.stop();
        tryVerify(() => !panel.visible && panel.tutorial === null);
        keyClick(Qt.Key_Escape);
        Preferences.dialogShown = false;
        tryVerify(() => item("preferences.ok") === null);
    }

    function cleanupTestCase() {
        Session.closeProject();
        window?.destroy();
    }

    function item(name): var {
        return ItemLocator.find(window, name);
    }
    function click(name) {
        tryVerify(() => item(name) !== null, 5000, name);
        mouseClick(item(name));
    }
    function tab(): string {
        const bar = ItemLocator.find(window, "preferences.tab.appearance").TabBar.tabBar;
        return bar.itemAt(bar.currentIndex).objectName;
    }
    function settled(step) {
        tryVerify(() => panel.step === panel.firstStep + step && !panel.settling && !panel.leaving, 15000, `step ${panel.step - panel.firstStep}, not ${step}`);
    }
    function begin(tutorial) {
        panel.begin(tutorial, false);
        tryVerify(() => panel.opened && !panel.settling, 15000);
    }
    function steps(more) {
        begin({
            id: "test-reach",
            title: "Test",
            steps: more.map(([target, check, side]) => ({
                        title: target,
                        text: "A step of the test.",
                        page: "experiment",
                        target: target,
                        check: check,
                        tab: side ?? "basic"
                    }))
        });
    }

    // Preferences opens on the tab used last, as the user left it or as the tour itself did the first time.
    function test_the_tour_of_preferences_shows_its_tabs_data() {
        return [
            {
                tag: "from Updates",
                last: "preferences.tab.updates"
            },
            {
                tag: "from Interface",
                last: "preferences.tab.interface"
            }
        ];
    }
    function test_the_tour_of_preferences_shows_its_tabs(data) {
        click("appBar.button.preferences");
        click(data.last);
        tryVerify(() => tab() === data.last);
        click("preferences.ok");
        tryVerify(() => item("preferences.ok") === null);
        begin(ApplicationInfo.tutorials().find(entry => entry.id === "tour-preferences"));
        if (panel.introducing)
            panel.forward();
        settled(0);
        compare(tab(), "preferences.tab.appearance");
        panel.forward();
        settled(1);
        compare(tab(), "preferences.tab.appearance");
        compare(panel.placedTarget?.objectName, "preferences.colours");
        panel.forward();
        settled(2);
        compare(tab(), "preferences.tab.interface");
        panel.forward();
        settled(3);
        compare(tab(), "preferences.tab.updates");
        panel.back();
        settled(2);
        compare(tab(), "preferences.tab.interface");
        panel.back();
        settled(1);
        compare(tab(), "preferences.tab.appearance");
        compare(panel.placedTarget?.objectName, "preferences.colours");
        // The tabs are the user's again: the one clicked stays.
        click("preferences.tab.projects");
        wait(1000);
        compare(tab(), "preferences.tab.projects");
    }

    function fold(name) {
        const group = item(name);
        verify(group.collapsible);
        if (!group.collapsed)
            mouseClick(group, 60, 10);
        tryVerify(() => group.collapsed, 3000, `${name} folded by a click on its title`);
    }
    function test_next_opens_a_menu_in_a_folded_group_data() {
        return [
            {
                tag: "the online database",
                target: "experiments.load.experimentWeb",
                check: "web-dialog:experiment",
                done: () => item("onlineLoad.source") !== null
            },
            {
                tag: "the menu",
                target: "experiments.load",
                check: "menu:experiments.load.experimentWeb",
                done: () => item("experiments.load.experimentWeb") !== null
            }
        ];
    }
    function test_next_opens_a_menu_in_a_folded_group(data) {
        steps([["", ""], [data.target, data.check], ["", ""]]);
        fold("group.experiments");
        panel.forward();
        settled(1);
        tryCompare(item("group.experiments"), "collapsed", false);
        // Folded again with the card standing, Next still does the step.
        fold("group.experiments");
        wait(600);
        verify(item("group.experiments").collapsed, "the group stays as the user has it");
        panel.forward();
        tryVerify(data.done, 10000);
        settled(2);
        keyClick(Qt.Key_Escape);
    }

    function test_back_to_a_field_a_later_choice_took_away() {
        const model = "microstructure.size_model.0", size = "microstructure.lbco.size.size_lorentz";
        steps([[model, `pick:${model}=Isotropic`], [size, `field:${size}=0`], [model, `pick:${model}=Crystallite shape`], ["microstructure.lbco.size.length_1", "field:microstructure.lbco.size.length_1=50"], ["", ""]]);
        const forward = from => {
            for (let step = from; step < 5; ++step) {
                panel.forward();
                settled(step);
            }
        };
        const back = from => {
            for (let step = from; step > 0; --step) {
                panel.back();
                settled(step);
            }
        };
        forward(1);
        compare(item(size), null);
        back(3);
        compare(panel.placedTarget?.objectName, model, "the card points at the choice that took the field away");
        forward(2);
        // The choice taken back on that card, the field is there again and the card points at it.
        back(3);
        const box = item(model);
        mouseClick(box, box.width - 10, box.height / 2);
        tryVerify(() => box.popup.opened);
        mouseClick(box.popup.contentItem.itemAtIndex(box.find("Isotropic")));
        tryVerify(() => panel.placedTarget?.objectName === size, 5000);
    }
}
