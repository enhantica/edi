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
        open("pd-neut-cwl_lbco-hrpt");
    }
    function open(project) {
        verify(Session.openProject(ExampleRoots.fixedUrl(`${project}/project`)), Session.lastError);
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
    function choose(name, text) {
        const box = item(name);
        mouseClick(box, box.width - 10, box.height / 2);
        tryVerify(() => box.popup.opened);
        mouseClick(box.popup.contentItem.itemAtIndex(box.find(text)));
        tryVerify(() => !box.popup.visible);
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
            steps: more.map(([target, check, side, page]) => ({
                        title: target,
                        text: "A step of the test.",
                        page: page ?? "experiment",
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
        choose(model, "Isotropic");
        tryVerify(() => panel.placedTarget?.objectName === size, 5000);
    }
    // The parameter of such a field leaves the Parameters table too. A later step sets the table's filter, which took nothing.
    function test_back_to_a_parameter_a_later_choice_took_away() {
        const model = "microstructure.size_model.0", free = "experiment.microstructure.lbco.size_lorentz";
        const filter = "parameters.category";
        steps([[model, `pick:${model}=Isotropic`], ["appBar.tab.analysis", "page:analysis"], [filter, `pick:${filter}=Microstructure`, "basic", "analysis"], [`parameters.free@${free}`, `untick:${free}`, "basic", "analysis"], [filter, `pick:${filter}=Instrument`, "basic", "analysis"], ["appBar.tab.experiment", "page:experiment", "", "analysis"], [model, `pick:${model}=Crystallite shape`], ["", ""]]);
        for (let step = 1; step < 8; ++step) {
            panel.forward();
            settled(step);
        }
        for (let step = 6; step > 2; --step) {
            panel.back();
            settled(step);
        }
        compare(panel.parameterNamed(free), null);
        compare(panel.placedTarget, null, "the filter is not the choice that took the parameter away");
        panel.forward();
        settled(4);
    }
    // A size model chosen by hand takes the parameter away too, and no later card brings a model back before the fit.
    function test_back_to_a_parameter_the_user_took_away() {
        open("pd-neut-cwl_lbco-hrpt");
        const model = "microstructure.size_model.0", size = "experiment.microstructure.lbco.size_lorentz";
        const scale = "experiment.linked_structures.lbco.scale";
        steps([[model, `pick:${model}=Isotropic`], ["appBar.tab.analysis", "page:analysis"], [`parameters.free@${size}`, `untick:${size}`, "basic", "analysis"], [`parameters.free@${scale}`, `tick:${scale}`, "basic", "analysis"], ["", "", "basic", "analysis"]]);
        for (let step = 1; step < 5; ++step) {
            panel.forward();
            settled(step);
        }
        for (let step = 3; step > 1; --step) {
            panel.back();
            settled(step);
        }
        click("appBar.tab.experiment");
        tryVerify(() => item(model) !== null && !window.pagesSlide, 10000);
        choose(model, "Crystallite shape");
        click("appBar.tab.analysis");
        tryVerify(() => item("parameters.list") !== null && !window.pagesSlide, 10000);
        tryVerify(() => panel.parameterNamed(size) === null && Session.project.readyForEdit(), 10000);
        panel.forward();
        wait(1500);
        compare(panel.step, panel.firstStep + 2, "Next waits for the parameter");
    }

    // Lesson 3.14 from the choice of Ikeda-Carpenter on. Its fields go with another choice on the card after it, which no
    // later card asks for: the lesson must not run on to a fit of that function.
    function test_back_to_fields_an_earlier_choice_took_away() {
        open("pd-neut-tof_si-sepd");
        const lesson = ApplicationInfo.tutorials().find(entry => entry.id === "lesson-3.14").steps;
        const first = lesson.findIndex(step => step.check === "token:peak_profile.function=tof_ikeda_carpenter");
        begin({
            id: "test-earlier",
            title: "Test",
            steps: lesson.slice(first, first + 6)
        });
        for (let step = 1; step < 6; ++step) {
            panel.forward();
            settled(step);
        }
        for (let step = 4; step > 0; --step) {
            panel.back();
            settled(step);
        }
        choose("peak_profile.function", "Pseudo-Voigt");
        tryVerify(() => item("instrument_profile.rise_alpha_1") === null);
        panel.forward();
        settled(2);
        panel.forward();
        wait(1500);
        compare(panel.step, panel.firstStep + 2, "Next waits for the field");
        // The function chosen again, its field is there and Next goes on.
        choose("peak_profile.function", "Ikeda-Carpenter");
        tryVerify(() => panel.placedTarget?.objectName === "instrument_profile.rise_alpha_1", 5000);
        panel.forward();
        settled(3);
        open("pd-neut-cwl_lbco-hrpt");
    }

    // The values of a dialog closed since, by its OK or by Cancel.
    function test_back_to_the_values_of_a_closed_dialog_data() {
        return [
            {
                tag: "done",
                button: "experiments.createDialog.create"
            },
            {
                tag: "cancelled",
                button: "experiments.createDialog.cancel"
            }
        ];
    }
    function test_back_to_the_values_of_a_closed_dialog(data) {
        const type = "experiments.createDialog.type";
        steps([["experiments.create", `shown:${type}`], [`${type}.radiationProbe`, `token:${type}.radiationProbe=xray`], [`${type}.scatteringType`, `token:${type}.scatteringType=total`], ["experiments.createDialog.create", "rows:experiments.createDialog.create=2"], ["", ""]]);
        for (let step = 1; step < 4; ++step) {
            panel.forward();
            settled(step);
        }
        click(data.button);
        tryVerify(() => item(type) === null);
        if (data.tag === "done")
            settled(4);
        while (panel.step > panel.firstStep + 1) {
            const step = panel.step - panel.firstStep - 1;
            panel.back();
            settled(step);
        }
        panel.forward();
        if (data.tag === "done") {
            settled(2);
            panel.forward();
            settled(3);
            panel.forward();
            settled(4);
        } else {
            wait(1500);
            compare(panel.step, panel.firstStep + 1, "nothing is created: Next waits");
            panel.back();
            settled(0);
            panel.forward();
            settled(1);
            tryVerify(() => item(`${type}.radiationProbe`) !== null, 5000, "the dialog is open again");
            click("experiments.createDialog.cancel");
        }
        panel.stop();
        tryVerify(() => !panel.visible && panel.tutorial === null);
        open("pd-neut-cwl_lbco-hrpt");
    }

    // The cards of an online search whose dialog is closed since, by the entry's load or with nothing loaded: lesson 3.2's structure,
    // from the examples of this tree, which the tier serves from a folder (tools/ci/app-test.sh).
    function test_back_to_a_finished_online_search_data() {
        return [
            {
                tag: "loaded"
            },
            {
                tag: "closed"
            }
        ];
    }
    function test_back_to_a_finished_online_search(data) {
        Session.closeProject();
        verify(Session.startUntitledProject());
        AppState.open(AppState.Page.Structure);
        tryVerify(() => item("structures.load") !== null && !window.pagesSlide, 30000);
        const lesson = ApplicationInfo.tutorials().find(entry => entry.id === "lesson-3.2").steps;
        const first = lesson.findIndex(step => step.check === "menu:structures.load.web");
        const cards = lesson.slice(first, first + 6);
        compare(cards.map(step => step.check.split(":")[0]).join(" "), "menu web-dialog pick field web-search web-row");
        begin({
            id: "test-search",
            title: "Test",
            steps: cards.concat([
                {
                    title: "End",
                    text: "A step of the test.",
                    page: "structure",
                    target: "",
                    check: ""
                }
            ])
        });
        for (let step = 1; step < 6; ++step) {
            panel.forward();
            settled(step);
        }
        if (data.tag === "loaded") {
            panel.forward();
            settled(6);
        } else {
            click("onlineLoad.close");
        }
        tryVerify(() => item("onlineLoad.field.id") === null);
        while (panel.step > panel.firstStep + 2) {
            const step = panel.step - panel.firstStep - 1;
            panel.back();
            settled(step);
        }
        panel.forward();
        if (data.tag === "loaded") {
            for (let step = 3; step < 6; ++step) {
                settled(step);
                panel.forward();
            }
            settled(6);
            compare(item("onlineLoad.field.id"), null, "nothing is searched again");
        } else {
            wait(1500);
            compare(panel.step, panel.firstStep + 2, "nothing is loaded: Next waits");
        }
        panel.stop();
        tryVerify(() => !panel.visible && panel.tutorial === null);
        open("pd-neut-cwl_lbco-hrpt");
    }

    // The online database opened again after its load: Next leaves the loaded entry's card and closes it, so the next
    // search of lesson 5.3 opens its own. What the user typed in it, or opened on another card, stays open.
    function test_a_search_opened_again_closes_data() {
        return [
            {
                tag: "by Next",
                open: false
            },
            {
                tag: "source chosen",
                open: false
            },
            {
                tag: "typed in",
                open: true
            },
            {
                tag: "opened by hand",
                open: true
            }
        ];
    }
    function test_a_search_opened_again_closes(data) {
        Session.closeProject();
        verify(Session.startUntitledProject());
        AppState.open(AppState.Page.Structure);
        tryVerify(() => item("structures.load") !== null && !window.pagesSlide, 30000);
        const lesson = ApplicationInfo.tutorials().find(entry => entry.id === "lesson-5.3").steps;
        const first = lesson.findIndex(step => step.check === "menu:structures.load.web");
        const cards = lesson.slice(first, first + 10);
        compare(cards.map(step => (step.check ?? "").split(":")[0]).join(" "), "menu web-dialog pick field web-search web-row page menu web-dialog ");
        begin({
            id: "test-search-again",
            title: "Test",
            steps: cards
        });
        const forward = (from, to) => {
            for (let step = from; step <= to; ++step) {
                panel.forward();
                settled(step);
            }
        };
        const back = to => {
            while (panel.step > panel.firstStep + to) {
                const step = panel.step - panel.firstStep - 1;
                panel.back();
                settled(step);
            }
        };
        const online = () => item("onlineLoad.field.id") !== null;
        window.requestActivate();
        tryCompare(window, "active", true);
        forward(1, 6);
        tryVerify(() => !online());
        if (data.tag === "opened by hand") {
            const entry = cards[3].check.split("=")[1];
            click("structures.load");
            click("structures.load.web");
            tryVerify(online, 10000);
            choose("onlineLoad.source", cards[2].check.split("=")[1]);
            tryVerify(() => panel.searchedFor("structure", entry), 20000, "the source brings its last search back");
            back(5);
        } else {
            back(0);
            forward(1, 2);
            if (data.tag === "source chosen")
                choose("onlineLoad.source", cards[2].check.split("=")[1]);
            forward(3, 5);
            verify(online(), "opened again by Next");
            if (data.tag === "typed in") {
                mouseClick(item("onlineLoad.field.name"));
                keyClick("x");
                tryCompare(item("onlineLoad.field.name"), "text", "x");
            }
        }
        forward(6, 6);
        wait(500);
        compare(online(), data.open);
        if (data.open)
            click("onlineLoad.close");
        else
            forward(7, 9);
        panel.stop();
        tryVerify(() => !panel.visible && panel.tutorial === null);
        open("pd-neut-cwl_lbco-hrpt");
    }
}
