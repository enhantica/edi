// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest

import EasyApplication.Gui.Elements as EaElements

import edi.app

// What the user goes to while a dialog fades keeps the focus; without a click it returns to where it was. The chat's
// own field: AssistantUiTests::aClickIntoTheChatOutlastsADialog.
TestCase {
    id: test

    name: "DialogFocus"
    when: windowShown

    property var window: null
    property Item cell: null
    property Item message: null
    property var dialog: null

    Component {
        id: textField

        EaElements.TextField {
            x: 20
            y: 20
            width: 200
        }
    }
    Component {
        id: maker

        AppDialog {
            readonly property Item field: inside
            readonly property Item cross: closes

            // Over neither of the two fields.
            x: 100
            width: 400
            height: 250
            focus: true
            standardButtons: Dialog.Ok | Dialog.Cancel
            // Longer than edi's own fade, so that the typing surely starts within it.
            exit: Transition {
                NumberAnimation {
                    property: "opacity"
                    to: 0
                    duration: 1000
                }
            }

            EaElements.TextField {
                id: inside

                width: 200
            }
            EaElements.ToolButton {
                id: closes

                x: 250
                onClicked: dialog.close()
            }
        }
    }

    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        verify(window);
        // Keys go to the window of the test case.
        test.parent = window.contentItem;
        window.width = 1400;
        window.height = 900;
        window.visible = true;
        verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
        AppState.open(AppState.Page.Structure);
        tryVerify(() => window.pagesWanted > 0 && window.pagesBuilt === window.pagesWanted && !window.pagesSlide, 20000);
        const side = findChild(window.contentItem, "workflow.structure.sidebarHost");
        findChild(side, "group.atom_site").collapsed = false;
        tryVerify(() => findChild(side, "atomSite.label.0")?.visible ?? false);
        cell = findChild(side, "atomSite.label.0");
        // The chat lies in a popup of its own.
        Preferences.assistantShown = true;
        tryVerify(() => window.assistantPanel.opened && !AppState.moving, 20000);
        message = textField.createObject(window.assistantPanel.contentItem);
    }
    function cleanupTestCase() {
        Session.closeProject();
        window.destroy();
    }
    function cleanup() {
        dialog?.destroy();
        dialog = null;
        message.text = "";
    }
    // The chat covers the sidebar.
    function shown(place) {
        Preferences.assistantShown = place === "chat";
        tryVerify(() => window.assistantPanel.opened === (place === "chat") && window.assistantPanel.visible === (place === "chat") && !AppState.moving, 20000);
        // Found anew, as an edit builds the table again.
        cell = findChild(findChild(window.contentItem, "workflow.structure.sidebarHost"), "atomSite.label.0");
        return place === "chat" ? message : cell;
    }
    function opens(modal) {
        dialog = maker.createObject(window.contentItem, {
            parent: window.Overlay.overlay,
            modal: modal
        });
        dialog.open();
        tryVerify(() => dialog.opened);
        mouseClick(dialog.field);
        tryVerify(() => dialog.field.activeFocus);
    }
    function type(text) {
        for (const letter of text)
            keyClick(letter);
    }
    readonly property var ways: ({
            "Escape": () => keyClick(Qt.Key_Escape),
            "OK": () => mouseClick(dialog.standardButton(Dialog.Ok)),
            "Cancel": () => mouseClick(dialog.standardButton(Dialog.Cancel)),
            "cross": () => mouseClick(dialog.cross),
            "outside": () => mouseClick(window.contentItem, 5, window.height / 2)
        })
    function rows(places, kinds) {
        const all = [];
        for (const place of places)
            for (const way of Object.keys(ways))
                for (const modal of kinds)
                    all.push({
                        tag: `${way}, ${place}, ${modal ? "modal" : "modeless"}`,
                        way: way,
                        place: place,
                        modal: modal
                    });
        return all;
    }
    function test_a_click_during_the_fade_keeps_the_focus_data() {
        // A modal dialog takes each click itself until it is gone.
        return rows(["cell"], [false]);
    }
    function test_a_click_during_the_fade_keeps_the_focus(data) {
        const field = shown(data.place);
        // The dialog is opened from elsewhere, where the focus would go back to.
        findChild(window, "appBar.tab.structure").forceActiveFocus();
        opens(data.modal);
        ways[data.way]();
        tryVerify(() => !dialog.opened);
        verify(dialog.visible);
        mouseClick(field);
        verify(field.activeFocus);
        const before = field.text;
        type("ab");
        verify(dialog.visible);
        tryVerify(() => !dialog.visible);
        wait(50);
        verify(field.activeFocus, `${window.activeFocusItem}`);
        type("cd");
        compare(field.text.length, before.length + 4);
        verify(field.text.includes("abcd"), field.text);
        keyClick(Qt.Key_Escape);
    }
    function test_a_press_outlasts_the_dialog() {
        shown("cell");
        cell.forceActiveFocus();
        const save = findChild(window, "appBar.button.save");
        Session.project.currentStructure.atomSites.setText(1, "label", "Ba9");
        tryVerify(() => save.enabled);
        opens(false);
        ways["OK"]();
        mousePress(save);
        tryVerify(() => !dialog.visible);
        wait(100);
        verify(save.pressed);
        // Beside the button, so that nothing is saved.
        mouseMove(window.contentItem, 5, window.height / 2);
        mouseRelease(window.contentItem, 5, window.height / 2);
        Session.project.undo();
    }
    // Tab starts at the window's first control while the dialog fades.
    function test_tab_during_the_fade_does_not_move_the_focus() {
        const field = shown("cell");
        mouseClick(field);
        tryVerify(() => field.activeFocus);
        opens(false);
        keyClick(Qt.Key_Escape);
        keyClick(Qt.Key_Tab);
        verify(dialog.visible);
        tryVerify(() => !dialog.visible);
        tryVerify(() => field.activeFocus, 1000, `${window.activeFocusItem}`);
        keyClick(Qt.Key_Escape);
    }
    function test_a_double_click_returns_the_focus_data() {
        return rows(["chat", "cell"], [true, false]).filter(row => ["OK", "Cancel", "cross"].includes(row.way));
    }
    function test_a_double_click_returns_the_focus(data) {
        const field = shown(data.place);
        mouseClick(field);
        tryVerify(() => field.activeFocus);
        opens(data.modal);
        ways[data.way]();
        verify(dialog.visible);
        ways[data.way]();
        tryVerify(() => !dialog.visible);
        tryVerify(() => field.activeFocus, 1000, `${window.activeFocusItem}`);
        keyClick(Qt.Key_Escape);
    }
    function test_without_a_click_the_focus_returns_data() {
        return rows(["chat", "cell"], [true, false]);
    }
    function test_without_a_click_the_focus_returns(data) {
        const field = shown(data.place);
        mouseClick(field);
        tryVerify(() => field.activeFocus);
        opens(data.modal);
        ways[data.way]();
        tryVerify(() => !dialog.visible);
        tryVerify(() => field.activeFocus, 1000, `${window.activeFocusItem}`);
        keyClick(Qt.Key_Escape);
    }
}
