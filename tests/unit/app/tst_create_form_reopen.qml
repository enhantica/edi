// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

// A cancelled Create project form leaves nothing behind: the same button opens it again.
TestCase {
    id: test
    name: "CreateFormReopen"
    when: windowShown
    property var app
    Component {
        id: application
        Main {}
    }

    function init() {
        Session.closeProject();
        AppState.reset();
        app = application.createObject(null, {
            width: 1280,
            height: 900,
            visible: true
        });
        verify(app && waitForRendering(app.contentItem), "The application window is rendered");
    }
    function cleanup() {
        if (app)
            app.destroy();
        app = null;
        Session.closeProject();
    }

    function openForm() {
        Ui.click(test, Probe, app, "project.create");
        const dialog = SettingsProof.creationDialog(app);
        verify(dialog !== null, "Create project has its form");
        tryCompare(dialog, "opened", true, 3000, "The button opens the form");
        return dialog;
    }

    function test_cancelled_form_opens_again() {
        Ui.click(test, Probe, app, "home.start");
        for (let round = 0; round < 2; ++round) {
            const dialog = openForm();
            dialog.reject();
            tryCompare(dialog, "visible", false, 3000, "Cancel closes the form");
            wait(50); // the page tidies up on the next turn of the event loop
            verify(!Session.hasProject, "Cancel creates no project");
        }
        openForm().reject();
    }
}
