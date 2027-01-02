// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest

import EasyApplication.Gui.Elements as EaElements

import edi.app

// A dialog's buttons do their work once, also when they are pressed twice quickly: the second press comes while the dialog
// still fades.
TestCase {
    id: test

    name: "DialogAcceptsOnce"
    when: windowShown

    property var window: null
    property var dialog: null

    Component {
        id: maker

        AppDialog {
            readonly property Item own: action
            property int accepts: 0
            property int rejects: 0
            property int clicks: 0

            width: 400
            height: 250
            focus: true
            enterAccepts: true
            standardButtons: Dialog.Ok | Dialog.Cancel
            onAccepted: ++accepts
            onRejected: ++rejects

            EaElements.Button {
                id: action

                text: "Do it"
                onClicked: {
                    ++dialog.clicks;
                    dialog.close();
                }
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
    }
    function cleanupTestCase() {
        Session.closeProject();
        window.destroy();
    }
    function cleanup() {
        dialog?.destroy();
        dialog = null;
    }

    function test_create_structure_makes_one() {
        const before = Session.project.structures.rowCount();
        const side = findChild(window.contentItem, "workflow.structure.sidebarHost");
        let create = null;
        tryVerify(() => (create = findChild(side, "structures.create")) && create.visible && create.enabled);
        mouseClick(create);
        let ok = null;
        tryVerify(() => (ok = findChild(window, "structures.createDialog.create") ?? findChild(window.Overlay.overlay, "structures.createDialog.create")) && ok.visible);
        tryVerify(() => !AppState.moving);
        wait(300);  // the dialog has grown to its size
        mouseDoubleClickSequence(ok);
        tryVerify(() => !ok.visible);
        compare(Session.project.structures.rowCount(), before + 1);
    }

    // Its first opening starts lower than what it holds: a press there is not one outside the form.
    function test_pressed_while_it_first_opens() {
        const form = findChild(window, "feedback.form");
        const include = findChild(form, "feedback.include");
        verify(include.checked);
        form.open();
        tryVerify(() => form.visible && include.width > 0);
        mouseClick(include);
        verify(!form.closing, "the press does not close the form");
        verify(!include.checked, "the press reaches the box");
        include.checked = true;
        form.close();
        tryVerify(() => !form.visible);
    }

    // Opened again while it still fades, a dialog takes its buttons and Enter again.
    function test_opened_again_while_it_fades_data() {
        return [
            {
                tag: "OK",
                press: () => mouseClick(dialog.standardButton(Dialog.Ok))
            },
            {
                tag: "Enter",
                press: () => keyClick(Qt.Key_Return)
            }
        ];
    }
    function test_opened_again_while_it_fades(data) {
        dialog = maker.createObject(window.contentItem, {
            parent: window.Overlay.overlay
        });
        dialog.open();
        tryVerify(() => dialog.opened);
        mouseClick(dialog.standardButton(Dialog.Cancel));
        compare(dialog.rejects, 1);
        verify(dialog.visible && !dialog.opened, "the dialog still fades");
        dialog.open();
        tryVerify(() => dialog.opened, 5000, "the dialog opens again");
        data.press();
        compare(dialog.accepts, 1);
        tryVerify(() => !dialog.visible);
        compare(dialog.accepts, 1);
        compare(dialog.rejects, 1);
    }

    function test_pressed_twice_acts_once_data() {
        const key = (name, press) => ({
                    tag: name,
                    press: press,
                    from: "accepts"
                });
        return [key("OK", () => mouseClick(dialog.standardButton(Dialog.Ok))), key("Space on OK", () => {
                dialog.standardButton(Dialog.Ok).forceActiveFocus();
                keyClick(Qt.Key_Space);
            }), key("Enter", () => keyClick(Qt.Key_Return)), {
                tag: "Cancel",
                press: () => mouseClick(dialog.standardButton(Dialog.Cancel)),
                from: "rejects"
            }, {
                tag: "a button of its own",
                press: () => mouseClick(dialog.own),
                from: "clicks"
            }];
    }
    function test_pressed_twice_acts_once(data) {
        dialog = maker.createObject(window.contentItem, {
            parent: window.Overlay.overlay
        });
        // Opened again it takes its buttons again.
        for (let time = 1; time <= 2; ++time) {
            dialog.open();
            tryVerify(() => dialog.opened);
            data.press();
            compare(dialog[data.from], time);
            verify(dialog.visible, "the second press comes while the dialog still fades");
            data.press();
            tryVerify(() => !dialog.visible);
            compare(dialog[data.from], time);
        }
    }
}
