// SPDX-License-Identifier: BSD-3-Clause
import QtCore
import QtQuick
import QtTest

import edi.app

// The question about a constraint's row belongs to the Analysis page: leaving the page cancels it, and a row left with
// its page asks nothing, in a tutorial and outside one. The row waits as it was typed. What needs the project asks for
// the waiting row first, with its table shown.
TestCase {
    id: test
    name: "RowQuestionPage"
    when: windowShown

    property var window: null

    function initTestCase() {
        failOnWarning(/qml|QML|\.js:/);
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        verify(window);
        window.width = 1440;
        window.height = 900;
        window.visible = true;
        openCopy();
    }
    readonly property string folder: `${StandardPaths.writableLocation(StandardPaths.TempLocation)}/edi-row-question-${Date.now()}`
    property int copies: 0
    function openCopy() {
        verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_cosio-d20/project")), Session.lastError);
        verify(Session.saveProjectAs(`${folder}/copy-${++copies}`, false, false), Session.lastError);
        tryVerify(() => !Session.project.saving, 10000);
    }
    function cleanupTestCase() {
        Session.closeProject();
        window.destroy();
    }
    function cleanup() {
        window.height = 900;
        AppState.tutorialRunning = false;
        if (Session.hasProjectSetAside)
            Session.restoreProjectSetAside();
        const constraints = Session.project.analysis.constraints;
        constraints.answer(false);
        constraints.dropRow(0);
        tryVerify(() => questionWindow() === undefined, 3000);
        if (Session.untitled) {
            Session.closeProject();
            openCopy();
        }
    }

    function item(name) {
        return ItemLocator.find(window, name);
    }
    function questionWindow() {
        return AppState.openDialogs.find(dialog => dialog && dialog.objectName === "entry.question" && dialog.visible);
    }
    function showConstraints() {
        AppState.open(AppState.Page.Analysis);
        tryVerify(() => AppState.mainView?.pageKey === "analysis", 20000);
        tryVerify(() => item("sideBar.tab.extras") !== null, 5000);
        item("sideBar.tab.extras").click();
        tryVerify(() => item("group.constraint") !== null, 5000);
        item("group.constraint").collapsed = false;
        tryVerify(() => item("constraints.append") !== null, 5000, "the constraints table is shown");
    }

    // The constraint of the project the other way round, which asks before it is applied.
    function turned() {
        return Session.project.analysis.constraints.text(0, "expression").split(" = ").reverse().join(" = ");
    }
    // The table may still be filled or its page slide in, so the click is repeated until the cell has the cursor.
    function pointAtCell() {
        tryVerify(() => {
            const cell = item("constraint.expression.0");
            if (cell !== null && !cell.activeFocus)
                mouseClick(cell);
            return cell?.activeFocus ?? false;
        }, 5000, "the cell has the cursor");
        return item("constraint.expression.0");
    }
    // Typed into the cell, which keeps the cursor.
    function type(expression) {
        const cell = pointAtCell();
        cell.selectAll();
        for (const letter of expression)
            keyClick(letter);
        compare(cell.text, expression);
    }
    function verifyWaits(expression) {
        const constraints = Session.project.analysis.constraints;
        compare(constraints.question, "", "no question is open");
        verify(questionWindow() === undefined, "and none is shown");
        compare(constraints.text(0, "waiting"), "true", "the row waits");
        compare(constraints.text(0, "expression"), expression, "as it was typed");
    }

    function test_leaving_the_page_cancels_the_question_data() {
        return [
            {
                tag: "outside-a-tutorial",
                tutorial: false
            },
            {
                tag: "in-a-tutorial",
                tutorial: true
            }
        ];
    }
    function test_leaving_the_page_cancels_the_question(data) {
        AppState.tutorialRunning = data.tutorial;
        showConstraints();
        const typed = turned();
        type(typed);
        keyClick(Qt.Key_Return);
        tryVerify(() => questionWindow()?.opened ?? false, 3000, "the row asks");

        // Outside a tutorial the question blocks the page, so the first click only cancels it.
        const tab = item("appBar.tab.experiment");
        mouseClick(tab);
        if (!data.tutorial) {
            compare(AppState.mainView?.pageKey, "analysis");
            tryVerify(() => questionWindow() === undefined, 3000);
            mouseClick(tab);
        }
        tryVerify(() => AppState.mainView?.pageKey === "experiment", 8000);
        tryVerify(() => questionWindow() === undefined, 3000);
        verifyWaits(typed);
    }

    // The page goes while the cell still has the cursor, so the row is left only afterwards.
    function test_a_row_left_with_its_page_asks_nothing_data() {
        const rows = [];
        for (const tutorial of [false, true]) {
            for (const clicked of [false, true])
                rows.push({
                    tag: (clicked ? "clicked" : "opened") + (tutorial ? "-in-a-tutorial" : "-outside-a-tutorial"),
                    tutorial: tutorial,
                    clicked: clicked
                });
        }
        return rows;
    }
    function test_a_row_left_with_its_page_asks_nothing(data) {
        AppState.tutorialRunning = data.tutorial;
        showConstraints();
        const typed = turned();
        type(typed);
        if (data.clicked)
            mouseClick(item("appBar.tab.experiment"));
        else
            AppState.open(AppState.Page.Experiment);
        tryVerify(() => AppState.mainView?.pageKey === "experiment", 8000);
        wait(500);  // the row is left once the events of the page change are done, and a question would open then
        verifyWaits(typed);

        // Back on its page the row is as it was typed, and asks when it is left there.
        AppState.open(AppState.Page.Analysis);
        tryVerify(() => AppState.mainView?.pageKey === "analysis", 8000);
        wait(500);
        verifyWaits(typed);
        compare(pointAtCell().text, typed);
        keyClick(Qt.Key_Return);
        tryVerify(() => questionWindow() !== undefined, 3000);
        compare(Session.project.analysis.constraints.askingRow(), 0);
    }

    // Taken back before its window has faded in, a question leaves no window behind.
    function test_a_question_taken_back_at_once_closes_its_window() {
        showConstraints();
        const constraints = Session.project.analysis.constraints;
        constraints.enter(0, "expression", turned());
        constraints.leaveRow(0);
        verify(questionWindow() !== undefined);
        verify(!questionWindow().opened, "it is still fading in");
        verify(constraints.dropRow(0));
        compare(constraints.question, "");
        tryVerify(() => questionWindow() === undefined, 3000);
    }

    // A constraint typed on Analysis and left waiting there, with Experiment shown.
    function leaveWaiting() {
        showConstraints();
        const typed = turned();
        type(typed);
        AppState.open(AppState.Page.Experiment);
        tryVerify(() => AppState.mainView?.pageKey === "experiment", 8000);
        wait(300);
        verifyWaits(typed);
        return typed;
    }
    // The question is open over its own row.
    function verifyAsksAtItsTable(typed) {
        tryVerify(() => questionWindow()?.opened ?? false, 3000, "the waiting row asks");
        tryCompare(AppState.mainView, "pageKey", "analysis", 8000);
        const cell = item("constraint.expression.0");
        verify(cell !== null, "its table is shown");
        compare(cell.text, typed);
        wait(500);  // a group unfolds in one movement
        const top = cell.mapToItem(null, 0, 0);
        verify(top.x >= 0 && top.x < window.width && top.y > 0 && top.y + cell.height < window.height, `the row is in the window: ${top}`);
        compare(Session.project.analysis.constraints.askingRow(), 0);
    }

    property bool wentOn: false
    // Auto fit is missing here: it is offered only when nothing is free, and a constraint asks only about a free parameter.
    function test_what_needs_the_project_asks_first_data() {
        return ["save", "save-as", "download", "fit", "close", "report", "export"].map(tag => ({
                    tag: tag
                }));
    }
    function test_what_needs_the_project_asks_first(data) {
        const typed = leaveWaiting();
        // In the lowest window, and with the table's group folded, its row has to be brought into view.
        window.height = window.minimumHeight;
        ItemLocator.findAnywhere(window, "group.constraint").collapsed = true;
        const target = `${folder}/other-${Date.now()}`;
        wentOn = false;
        switch (data.tag) {
        case "save":
            mouseClick(item("appBar.button.save"));
            break;
        case "save-as":
            verify(!Session.saveProjectAs(target, false, false));
            break;
        case "download":
            Session.downloadWebProject();
            break;
        case "fit":
            Session.project.fit.start();
            break;
        case "close":
            AppState.afterChanges(() => wentOn = true);
            break;
        case "report":
            AppState.open(AppState.Page.Report);
            tryVerify(() => ItemLocator.findAnywhere(window, "report.save") !== null, 20000);
            ItemLocator.findAnywhere(window, "report.save").clicked();
            break;
        case "export":
            AppState.open(AppState.Page.Project);
            tryVerify(() => ItemLocator.findAnywhere(window, "group.getStarted") !== null, 20000);
            ItemLocator.findAnywhere(window, "group.getStarted").exportCopy("FullProf");
            compare(ItemLocator.findAnywhere(window, "group.getStarted").exportPicker, null, "no folder is asked for yet");
            break;
        }
        verifyAsksAtItsTable(typed);
        verify(!wentOn && !Session.project.fit.running && !Session.project.saving, "nothing went on");

        questionWindow().accept();
        tryVerify(() => questionWindow() === undefined, 3000);
        compare(Session.project.analysis.constraints.text(0, "waiting"), "false");
        compare(Session.project.analysis.constraints.text(0, "expression"), typed);
        verify(Session.project.modified);
        // The next round types the other way round again, about a free parameter.
        Session.project.undo();
        tryVerify(() => Session.project.analysis.constraints.text(0, "expression") !== typed, 5000);
    }

    // The first Save asks before the window that names the project opens.
    function test_the_first_save_asks_first() {
        Session.closeProject();
        verify(Session.startUntitledProject(), Session.lastError);
        const files = Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_cosio-d20/project/");
        verify(Session.project.loadStructure(files + "structures/cosio.edi"));
        verify(Session.project.loadExperiments([files + "experiments/d20.edi"]));
        const parameters = Session.project.parameters;
        for (const length of ["cosio.cell.length_a", "cosio.cell.length_b"]) {
            for (let row = 0; row < parameters.count; ++row) {
                const parameter = parameters.item(row, "parameter");
                if (parameter.fullName === length)
                    parameter.free = true;
            }
            Session.project.analysis.aliases.append();
        }
        verify(parameters.freeCount >= 2);
        showConstraints();
        const constraints = Session.project.analysis.constraints;
        const row = constraints.addRow();
        constraints.enter(row, "id", "equal");
        constraints.enter(row, "expression", "alias_2 = alias_1");
        AppState.open(AppState.Page.Structure);
        tryVerify(() => AppState.mainView?.pageKey === "structure", 20000);
        window.saveProject();
        tryVerify(() => questionWindow()?.opened ?? false, 3000, "the waiting row asks");
        tryCompare(AppState.mainView, "pageKey", "analysis", 8000);
        compare(constraints.askingRow(), 0);
        compare(AppState.openDialogs.filter(dialog => dialog && dialog.visible).length, 1, "the window that names it is not open");
    }

    // The project held aside by a tutorial counts a waiting row as unsaved: Keep working would lose it.
    function test_a_waiting_row_counts_in_the_project_set_aside() {
        verify(!Session.project.modified);
        leaveWaiting();
        verify(!Session.project.modified, "the row alone waits");
        verify(Session.setProjectAside(), Session.lastError);
        verify(Session.projectSetAsideModified);
        verify(Session.restoreProjectSetAside(), Session.lastError);
        verify(Session.project.rowsWaiting);
        Session.project.analysis.constraints.dropRow(0);
        verify(Session.setProjectAside(), Session.lastError);
        verify(!Session.projectSetAsideModified, "nothing waits any more");
        verify(Session.restoreProjectSetAside(), Session.lastError);
    }

    // A slow click: the row is left at the press, and the page only at the release.
    property int asked: 0
    Connections {
        target: Session.project ? Session.project.analysis.constraints : null
        function onAsked() {
            ++test.asked;
        }
    }
    function test_a_slow_click_on_a_page_tab_in_a_tutorial_asks_nothing() {
        AppState.tutorialRunning = true;
        showConstraints();
        const typed = turned();
        type(typed);
        asked = 0;
        const tab = item("appBar.tab.experiment");
        mousePress(tab);
        wait(300);
        compare(AppState.mainView?.pageKey, "analysis");
        mouseRelease(tab);
        tryVerify(() => AppState.mainView?.pageKey === "experiment", 8000);
        wait(500);
        compare(asked, 0, "no question opened and went");
        verifyWaits(typed);
    }
    // On its own page the question comes with the release.
    function test_a_slow_click_beside_the_row_in_a_tutorial_asks() {
        AppState.tutorialRunning = true;
        showConstraints();
        const typed = turned();
        type(typed);
        const beside = item("group.constraint");
        mousePress(beside, beside.width / 2, 5);
        wait(300);
        compare(questionWindow(), undefined);
        mouseRelease(beside, beside.width / 2, 5);
        tryVerify(() => questionWindow() !== undefined, 3000);
        compare(Session.project.analysis.constraints.askingRow(), 0);
    }
}
