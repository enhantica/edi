// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import "ExampleProjects.js" as FixedExamples
import QtQuick.Controls
import QtTest

import edi.app
import edi.app.test

// A field commits its text on Return or when the focus leaves it. A save and the unsaved-changes question take the text
// of the field still being typed in too: the text is in the saved file, and closing the window asks about it.
TestCase {
    id: test

    name: "SaveEndsTyping"
    when: windowShown

    property var window: null
    property int ran: 0
    property string folder: ""
    readonly property var question: findChild(window, "unsavedChanges")

    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, "The main window loads");
        window = component.createObject(null);
        verify(window, "The main window is made");
        window.visible = true;
        window.requestActivate();
        tryVerify(() => window.active && question !== null, 10000, "The main window is active");
        folder = TestFiles.copyFolder(FixedExamples.fixtureSource("pd-neut-cwl_lbco-hrpt"));
        verify(folder !== "", "The example is copied");
    }
    function cleanupTestCase() {
        Session.closeProject();
        window.destroy();
    }
    function init() {
        ran = 0;
        verify(Session.openProject(TestFiles.url(folder)), "The project opens");
        verify(!Session.project.modified && !Session.untitled && !Session.needsSaveAs, "The project opens with nothing to save");
        AppState.open(AppState.Page.Project);
        tryVerify(() => findChild(window, "project.description")?.visible ?? false, 10000, "The Project page is shown");
    }
    // Types `text` over the field's own and leaves the cursor in it.
    function type(name, text) {
        const field = findChild(window, name);
        // A page still being made takes the focus as its parts come in.
        let held = 0;
        tryVerify(() => {
            if (!field.activeFocus) {
                held = 0;
                field.forceActiveFocus();
            }
            return ++held > 10;
        }, 10000, "The field takes the focus");
        field.selectAll();
        for (const letter of text)
            keyClick(letter);
        compare(field.text, text, "The field holds the typed text");
        verify(!Session.project.modified, "nothing is committed while typing");
        return field;
    }
    function saved() {
        return TestFiles.readText(folder + "/project.edi");
    }

    function test_a_save_shortcut_data() {
        return [
            {
                tag: "description",
                field: "project.description",
                text: "abcdef"
            },
            {
                tag: "title",
                field: "project.title",
                text: "ghijkl"
            },
            {
                tag: "authors",
                field: "project.authors",
                text: "mnopqr"
            }
        ];
    }
    function test_a_save_shortcut(row) {
        const field = type(row.field, row.text);
        keyClick(Qt.Key_S, Qt.ControlModifier);
        tryVerify(() => saved().includes(row.text), 5000, "the typed text is in the saved file");
        tryVerify(() => !Session.project.modified && !Session.project.saving, 5000, "Nothing is left to save");
        // The typing goes on where it was.
        verify(field.activeFocus, "The field keeps the focus");
        keyClick("z");
        compare(field.text, row.text + "z", "The typing goes on where it was");
    }
    function test_b_closing_the_window_asks() {
        type("project.description", "stuvwx");
        window.close();
        tryVerify(() => question.opened, 5000, "the window asks before the text is lost");
        compare(Session.project.description, "stuvwx", "The project holds the typed text");
        question.reject();
        tryVerify(() => !question.visible, 5000, "Cancel closes the question");
        verify(window.visible, "Cancel keeps the window open");
    }
    function test_c_replacing_the_project_asks() {
        type("project.title", "yzabcd");
        AppState.afterChanges(() => ++test.ran, null);
        tryVerify(() => question.opened, 5000, "The app asks before the text is lost");
        compare(ran, 0, "The project stays until the answer");
        question.reject();
        tryVerify(() => !question.visible, 5000, "Cancel closes the question");
    }
    function test_d_a_field_left_as_it_was_changes_nothing() {
        findChild(window, "project.title").forceActiveFocus();
        AppState.afterChanges(() => ++test.ran, null);
        tryCompare(test, "ran", 1, 5000, "The action runs at once");
        verify(!question.visible, "Nothing is asked");
        verify(!Session.project.modified, "A field left as it was changes nothing");
    }
}
