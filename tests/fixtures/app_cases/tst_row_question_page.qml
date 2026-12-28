// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// The question about a constraint's row belongs to the Analysis page: leaving the page cancels it, in a tutorial and
// outside one, and the row waits as it was typed.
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
    }

    function item(name) {
        return ItemLocator.find(window, name);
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
        const constraints = Session.project.analysis.constraints;
        const before = constraints.text(0, "expression");
        const typed = before.split(" = ").reverse().join(" = ");
        constraints.enter(0, "expression", typed);
        constraints.leaveRow(0);
        compare(constraints.askingRow(), 0, "the edit asks first");
        tryVerify(() => AppState.openDialogs.some(dialog => dialog && dialog.objectName === "entry.question" && dialog.opened), 3000);

        // Outside a tutorial the question blocks the page, so the first click only cancels it.
        const tab = item("appBar.tab.experiment");
        mouseClick(tab);
        if (!data.tutorial) {
            compare(AppState.mainView?.pageKey, "analysis");
            tryVerify(() => !AppState.openDialogs.some(dialog => dialog && dialog.visible), 3000);
            mouseClick(tab);
        }
        tryVerify(() => AppState.mainView?.pageKey === "experiment", 8000);
        tryCompare(constraints, "question", "", 3000, "no question is left open");
        tryVerify(() => item("entry.question.ok") === null, 3000, "and none is shown on the other page");
        compare(constraints.text(0, "waiting"), "true", "the row waits");
        compare(constraints.text(0, "expression"), typed, "as it was typed");

        // Back on its page the row can be asked about again.
        showConstraints();
        constraints.leaveRow(0);
        compare(constraints.askingRow(), 0);
        verify(constraints.dropRow(0));
        compare(constraints.text(0, "expression"), before);
    }
}
