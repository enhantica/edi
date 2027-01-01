// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls.Basic
import QtTest

import edi.app

// The card of a step at a dialog: it fades out where it stands while the dialog closes, and the card of the step that
// opened the dialog shows again after Back.
TestCase {
    name: "TutorialCardAtDialogs"
    when: windowShown

    property var window: null
    property var panel: null
    property var places: []

    Connections {
        target: window
        enabled: panel !== null && panel.opacity > 0
        function onAfterAnimating() {
            const place = `${Math.round(panel.x)},${Math.round(panel.y)}`;
            if (places[places.length - 1] !== place)
                places.push(place);
        }
    }

    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        window.visible = true;
        panel = findChild(window, "tutorialPanel");
        verify(panel);
    }

    function cleanupTestCase() {
        window?.destroy();
    }

    function cleanup() {
        panel.stop();
        tryVerify(() => !panel.visible && panel.tutorial === null);
        for (const dialog of AppState.openDialogs)
            dialog?.close();
        Session.closeProject();
    }

    function shows(step) {
        tryVerify(() => panel.step === step && panel.shownStep === step && !panel.settling && panel.opacity === 1, 8000);
    }

    function test_the_card_stands_still_while_its_dialog_closes() {
        const dialog = findChild(window, "fit.results");
        verify(dialog);
        dialog.open();
        tryVerify(() => dialog.opened);
        panel.begin({
            id: "fixture-closing",
            title: "Close the results",
            steps: [
                {
                    page: "home",
                    target: "fit.results.ok",
                    text: "Close them with OK.",
                    check: "results-closed"
                },
                {
                    page: "home",
                    target: "",
                    text: "The results are closed."
                }
            ]
        }, false);
        shows(0);
        places = [];
        panel.forward();
        tryVerify(() => panel.opacity === 0);
        compare(places.length, 1, `the card went ${places.join(" ")}`);
        shows(1);
    }

    function test_back_onto_the_step_that_opened_the_dialog() {
        panel.begin({
            id: "fixture-back",
            title: "Create a project",
            steps: [
                {
                    page: "project",
                    target: "project.create",
                    text: "Create a project.",
                    check: "creating"
                },
                {
                    page: "project",
                    target: "createProject.name",
                    text: "Name it."
                }
            ]
        }, false);
        shows(0);
        panel.forward();
        shows(1);
        panel.back();
        shows(0);
        const dialog = AppState.openDialogs[AppState.openDialogs.length - 1];
        verify(dialog.visible, "Back leaves the dialog open");
        const card = Qt.rect(panel.x, panel.y, panel.width, panel.height);
        verify(!panel.intersects(card, Qt.rect(dialog.x, dialog.y, dialog.width, dialog.height)), "the card stands beside the dialog");
        verify(!panel.outlineBox?.visible, "no frame over the dialog, which hides the control");
        panel.forward();
        shows(1);
    }
}
