// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// The question about a constraint's row belongs to the Analysis page: leaving the page cancels it, and a row left with
// its page asks nothing, in a tutorial and outside one. The row waits as it was typed.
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
        verify(Session.openProject(Qt.resolvedUrl("../../../docs/user/cli/pd-neut-cwl_cosio-d20/project")), Session.lastError);
    }
    function cleanupTestCase() {
        Session.closeProject();
        window.destroy();
    }
    function cleanup() {
        AppState.tutorialRunning = false;
        const constraints = Session.project.analysis.constraints;
        constraints.answer(false);
        constraints.dropRow(0);
        tryVerify(() => questionWindow() === undefined, 3000);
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
}
