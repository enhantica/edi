// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import EasyApplication.Gui.Style as EaStyle

import edi.app

// The app bar and the Experiments table in the narrowest windows (edi ADR-0103 decision 2, ADR-0134).
TestCase {
    id: test

    name: "NarrowWindow"
    when: windowShown

    property var window: null
    readonly property var project: Session.project
    readonly property var leftButtons: ["appBar.button.save", "appBar.button.undo"]
    readonly property var pages: ["home", "project", "structure", "experiment", "analysis", "report"].map(page => `appBar.tab.${page}`)
    readonly property var rightButtons: ["appBar.button.sideBar", "assistant.toggle", "appBar.button.preferences"]

    function init() {
        failOnWarning(/(WorkflowTabButton|Main|AppSizes|ExperimentsGroup)\.qml.*(TypeError|ReferenceError|Binding loop)/);
        failOnWarning(/WorkflowTabButton: Binding loop/);
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        window.width = 1200;
        window.height = 640;
        window.visible = true;
        Preferences.sideBarInstead = true;
        Preferences.sideBarBeside = true;
    }
    function cleanup() {
        Session.closeProject();
        window.destroy();
        window = null;
    }
    function open(example) {
        verify(Session.openProject(Qt.resolvedUrl(`../../../docs/user/cli/${example}/project`)), Session.lastError);
        tryVerify(() => named("appBar.tab.report").enabled, 30000);
        AppState.open(AppState.Page.Experiment);
    }
    function resize(width) {
        window.width = width;
        tryCompare(AppSizes, "appWidth", width);
    }
    function named(name) {
        return findChild(window, name) ?? ItemLocator.findAnywhere(window, name);
    }
    function middle(item) {
        return item.mapToItem(null, item.width / 2, 0).x;
    }
    // The middle of each icon named, and half its width.
    function icons(names, size) {
        return names.map(name => ({
                    at: middle(named(name)),
                    half: size / 2
                }));
    }
    function gap(before, after) {
        return after.at - after.half - before.at - before.half;
    }
    function bar() {
        return [icons(leftButtons, EaStyle.Sizes.mediumIconPixelSize), icons(pages, EaStyle.Sizes.largeIconPixelSize), icons(rightButtons, EaStyle.Sizes.mediumIconPixelSize)];
    }
    // The line under the current page.
    function line() {
        const highlight = window.appBarCentralTabs.contentItem.highlightItem;
        return [middle(highlight), highlight.width];
    }

    function test_gaps_of_the_app_bar_data() {
        return [[360, 11, 5], [420, 13, 11], [500, 16, 16], [640, 16, 16]].map(([width, page, button]) => ({
                    tag: String(width),
                    width: width,
                    page: page,
                    button: button
                }));
    }
    function test_gaps_of_the_app_bar(data) {
        resize(data.width);
        const inside = icons => icons.slice(1).map((icon, index) => gap(icons[index], icon));
        tryVerify(() => Math.abs(gap(bar()[1][0], bar()[1][1]) - data.page) < 0.01);
        const [before, tabs, after] = bar();
        inside(tabs).forEach(gap => fuzzyCompare(gap, data.page, 0.01));
        // From 600 px more buttons stand between these.
        if (data.width < 600)
            inside(before).concat(inside(after)).forEach(gap => fuzzyCompare(gap, data.button, 0.01));
        // The three parts stand further apart than their icons.
        verify(gap(before[1], tabs[0]) > data.page, String(gap(before[1], tabs[0])));
        verify(gap(tabs[5], after[0]) > data.page, String(gap(tabs[5], after[0])));
        verify(before[0].at - before[0].half >= 8);
        verify(after[2].at + after[2].half <= data.width - 8);
    }

    // Each icon keeps to its place while the window grows: one of its edges, or its middle.
    function test_the_app_bar_never_jumps() {
        resize(360);
        wait(300);
        let last = null;
        for (let width = 360; width < 600; width += 3) {
            resize(width);
            for (const row of window.appBar.children)
                waitForItemPolished(row);
            const at = bar();
            const now = at[0].map(icon => icon.at).concat(at[1].map(icon => icon.at - width / 2), at[2].map(icon => icon.at - width));
            if (last)
                now.forEach((x, index) => verify(Math.abs(x - last[index]) <= 7, `${width}: icon ${index} by ${x - last[index]}`));
            last = now;
        }
    }

    function test_the_line_stays_under_its_icon() {
        open("pd-neut-cwl_lbco-hrpt");
        const page = named("appBar.tab.experiment");
        tryVerify(() => Math.abs(line()[0] - middle(page)) < 0.6);
        for (const width of [360, 1200, 360, 640, 420]) {
            resize(width);
            tryVerify(() => Math.abs(line()[0] - middle(page)) < 0.6 && Math.abs(line()[1] - page.width) < 0.6, 250, `${width}: ${line()} for ${middle(page)}, ${page.width}`);
        }
        // Another page: it slides there.
        wait(400);
        compare(window.appBarCentralTabs.contentItem.highlightMoveDuration, 250);
        AppState.open(AppState.Page.Structure);
        tryVerify(() => Math.abs(line()[0] - middle(named("appBar.tab.structure"))) < 0.6);
    }

    function test_the_remove_button_is_whole_data() {
        return [
            {
                tag: "with the instrument file",
                example: "pd-neut-cwl_lbco-hrpt",
                file: true
            },
            {
                tag: "without it",
                example: "sc-neut-cwl_cosio-heidi",
                file: false
            }
        ];
    }
    function test_the_remove_button_is_whole(data) {
        open(data.example);
        resize(360);
        tryVerify(() => named("experiments.list") !== null && named("experiments.remove.0") !== null, 20000);
        const table = named("experiments.list");
        const button = named("experiments.remove.0");
        const fitted = named("experiments.header.fitted");
        const file = named("experiments.header.instrument");
        compare(table.showsInstrument, data.file);
        for (const name of ["", "longname_abc", "a_much_longer_name_of_an_experiment"]) {
            if (name !== "")
                project.currentExperiment.name = name;
            tryVerify(() => named("experiments.name.0").value === (name || project.currentExperiment.name));
            tryVerify(() => button.mapToItem(table, button.width, 0).x <= table.width + 0.1 && button.width >= 20, 2000, `${name}: ${button.mapToItem(table, button.width, 0).x} of ${table.width}`);
            verify(named("experiments.name.0").width >= 40);
            verify(Math.abs(table.mapToItem(null, 0, 0).x + table.width - middle(named("experiments.duplicate")) - named("experiments.duplicate").width / 2) < 1, "as wide as the buttons below");
        }
        // The titles that became icons say their words in the tooltip.
        verify(fitted.drawn && fitted.shortened);
        compare(fitted.fullText, "Fitted");
        compare(file.drawn, data.file);
        if (data.file) {
            verify(file.shortened);
            compare(file.fullText, "Instrument file");
            compare(named("experiments.loadInstrument.0").arrowOnly, true);
        }
        // With room for the words they are back.
        resize(800);
        tryVerify(() => !fitted.drawn && !file.drawn);
        compare(fitted.text, "Fitted");
    }
}
