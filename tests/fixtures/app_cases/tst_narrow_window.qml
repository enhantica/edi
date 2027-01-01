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
        start();
    }
    function start() {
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
        shut();
        AppSizes.barLeftInset = -1;
        EaStyle.Sizes.fontPixelSize = 14;
    }
    // The window is gone before the font changes: it would measure all its dialogs again.
    function shut() {
        window.destroy();
        window = null;
        wait(0);
        gc();
        wait(0);
    }
    // The window anew with another font size, as the desktop's setting gives it at the start.
    function restart(fontSize) {
        shut();
        EaStyle.Sizes.fontPixelSize = fontSize;
        start();
    }
    function open(example) {
        verify(Session.openProject(Qt.resolvedUrl(`../../../tests/fixtures/projects/${example}/project`)), Session.lastError);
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
        return [icons(leftButtons, EaStyle.Sizes.mediumIconPixelSize), icons(pages, AppSizes.bar.pageIcon), icons(rightButtons, EaStyle.Sizes.mediumIconPixelSize)];
    }
    // The part of a file cell that takes the press.
    function findPress(cell) {
        return Array.from(cell.children).find(child => child.clicked !== undefined && child.width === cell.arrowWidth) ?? null;
    }
    // The line under the current page.
    function line() {
        const highlight = window.appBarCentralTabs.contentItem.highlightItem;
        return [middle(highlight), highlight.width];
    }

    function test_gaps_of_the_app_bar_data() {
        return [[360, 11, 5], [420, 13, 12], [500, 14, 16], [640, 14, 16]].map(([width, page, button]) => ({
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

    // Whatever takes the room: every icon is in the window, none over another, each with 24 px to press.
    function test_the_app_bar_fits_data() {
        return [
            {
                tag: "as it is",
                font: 14,
                left: -1,
                icon: 25
            },
            {
                tag: "font scale 1.25",
                font: 18,
                left: -1,
                icon: 32
            },
            {
                tag: "macOS",
                font: 14,
                left: 20,
                icon: 25
            },
            {
                tag: "macOS, font scale 1.25",
                font: 18,
                left: 20,
                icon: 31
            }
        ];
    }
    function test_the_app_bar_fits(data) {
        restart(data.font);
        window.trafficLightsLeft = data.left;
        for (const width of [360, 380, 420, 500, 640]) {
            resize(width);
            for (const row of window.appBar.children)
                waitForItemPolished(row);
            const names = leftButtons.concat(pages, rightButtons);
            const places = names.map(name => {
                const item = named(name);
                const x = item.mapToItem(null, 0, 0).x;
                verify(item.width >= 24, `${width}: ${name} ${item.width}`);
                return [x, x + item.width];
            });
            verify(places[0][0] >= Math.max(0, data.left), `${width}: ${places[0]}`);
            verify(places[places.length - 1][1] <= width, `${width}: ${places[places.length - 1]}`);
            places.slice(1).forEach((place, index) => verify(place[0] >= places[index][1] - 0.01, `${width}: ${names[index + 1]} at ${place[0]}, ${names[index]} to ${places[index][1]}`));
            if (width === 360) {
                compare(AppSizes.bar.pageIcon, data.icon);
                // A press at the very top or bottom of the bar, at a button's edge, is the button's.
                const button = named("appBar.button.preferences");
                for (const y of [1, window.appBar.height - 2]) {
                    const at = button.mapFromItem(window.appBar, 0, y);
                    mousePress(button, 1, at.y);
                    verify(button.pressed, `${y}`);
                    mouseMove(button, -100, at.y);
                    mouseRelease(button, -100, at.y);
                    verify(!button.pressed && !Preferences.dialogShown);
                }
            }
        }
        compare(AppSizes.bar.pageIcon, EaStyle.Sizes.largeIconPixelSize);
    }

    // On Windows the strip of the window's own buttons lies over the top of the bar: the buttons take the press below it,
    // and what is drawn stays where it was.
    function test_the_window_buttons_keep_their_strip_data() {
        return [
            {
                tag: "as it is",
                font: 14,
                strip: 31,
                left: 46
            },
            {
                tag: "font scale 1.25",
                font: 18,
                strip: 31,
                left: 68
            },
            {
                tag: "a strip nearly as high as the bar",
                font: 14,
                strip: 70,
                left: 24
            }
        ];
    }
    function test_the_window_buttons_keep_their_strip(data) {
        restart(data.font);
        resize(360);
        const buttons = leftButtons.concat(rightButtons).map(named);
        const places = () => buttons.map(button => [button.contentItem.mapToItem(null, 0, button.contentItem.height / 2).y, button.background.mapToItem(null, 0, 0).y, button.background.height]);
        tryVerify(() => buttons.every(button => button.height === window.appBar.height && button.mapToItem(window.appBar, 0, 0).y === 0));
        const before = places();
        window.windowButtonsStrip = data.strip;
        for (const row of window.appBar.children)
            waitForItemPolished(row);
        const top = window.appBar.height - data.left;
        for (const button of buttons) {
            tryVerify(() => Math.abs(button.mapToItem(window.appBar, 0, 0).y - top) < 0.6, 1000, `${button.objectName}: ${button.mapToItem(window.appBar, 0, 0).y} for ${top}`);
            compare(button.height, data.left);
            verify(button.width >= 24);
        }
        places().forEach((place, index) => place.forEach((value, part) => verify(Math.abs(value - before[index][part]) < 0.1, `${buttons[index].objectName}: ${place} for ${before[index]}`)));
        // A press just below the strip is the button's, one in the strip is not.
        const button = named("appBar.button.preferences");
        for (const [y, taken] of [[top + 2, true], [top - 2, false]]) {
            const at = button.mapFromItem(window.appBar, 0, y);
            mousePress(button, button.width / 2, at.y);
            compare(button.pressed, taken, String(y));
            mouseMove(button, -100, at.y);
            mouseRelease(button, -100, at.y);
        }
        // With room the buttons are as always.
        resize(640);
        tryCompare(button, "height", EaStyle.Sizes.toolButtonHeight);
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
        // Another page, also just after the window changed: it slides there.
        resize(500);
        wait(50);
        compare(window.appBarCentralTabs.contentItem.highlightMoveDuration, 250);
        AppState.open(AppState.Page.Structure);
        tryVerify(() => Math.abs(line()[0] - middle(named("appBar.tab.structure"))) < 0.6);
    }

    function test_the_remove_button_is_whole_data() {
        const rows = [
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
        return rows.map(row => Object.assign({
                font: 14
            }, row)).concat(rows.map(row => Object.assign({}, row, {
                tag: `${row.tag}, font scale 1.25`,
                font: 18
            })));
    }
    function test_the_remove_button_is_whole(data) {
        if (data.font !== 14)
            restart(data.font);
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
            // Its own button, with the icon in it, too.
            const inner = button.children[0];
            verify(inner.width >= 24 && inner.mapToItem(table, inner.width, 0).x <= table.width + 0.1 && inner.mapToItem(button, 0, 0).x >= -0.1, `${inner.x}, ${inner.width} in ${button.width}`);
            verify(named("experiments.name.0").width >= (data.font === 14 ? 40 : 20), String(named("experiments.name.0").width));
            // No column reaches over the next one.
            verify(table.columns.every(column => column >= 0) && table.rowsWidth <= table.width + 0.1, `${table.columns} in ${table.width}`);
            verify(Math.abs(table.mapToItem(null, 0, 0).x + table.width - middle(named("experiments.duplicate")) - named("experiments.duplicate").width / 2) < 1, "as wide as the buttons below");
        }
        // The titles that became icons say their words in the tooltip.
        verify(fitted.drawn && fitted.shortened);
        compare(fitted.fullText, "Fitted");
        compare(file.drawn, data.file);
        if (data.file) {
            verify(file.shortened);
            compare(file.fullText, "Instrument file");
            const arrow = named("experiments.loadInstrument.0");
            compare(arrow.arrowOnly, true);
            compare(arrow.accessibleName, "Load an instrument file");
            verify(arrow.arrowWidth >= 24);
            const press = findPress(arrow);
            compare(press.width, arrow.arrowWidth);
            compare(press.height, arrow.height);
            compare(press.Accessible.name, "Load an instrument file");
            verify(press.mapToItem(table, press.width, 0).x <= button.mapToItem(table, 0, 0).x + 0.1);
        }
        // With room for the words they are back.
        resize(data.font === 14 ? 800 : 1000);
        tryVerify(() => !fitted.drawn && !file.drawn);
        compare(fitted.text, "Fitted");
    }
}
