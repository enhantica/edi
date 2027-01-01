// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

OnlineLoadSession {
    function input() {
        const record = SettingsProof.fileObservation(mailbox, "save.json");
        verify(record.exists, "The save names its project and place");
        return JSON.parse(record.text);
    }

    // A save may end within the call or some time after it.
    function settled() {
        settle();
        const project = Session.project;
        return !Session.saveGoesOn() && !project.saving && !project.calculating && project.readyForEdit();
    }

    function check_open() {
        Session.closeProject();
        verify(Session.openProject(input().project), "The linked scan opens: " + Session.lastError);
        const project = Session.project;
        tryVerify(() => settled() && project.scan && project.datasets.count === input().files && Probe.datasetReady(project),
                  10000, "Every linked file is a dataset and the shown one is ready");
    }

    function start(action) {
        const wanted = input();
        Session.clearError();
        Session.project.title = "Saved as " + action + " " + wanted.files;
        tryVerify(() => settled(), 5000, "The edit is in the project before the save starts");
        // The user's answer to where the data go.
        Session.setNextSaveData(action === "copy" ? "copy" : "linked");
        if (action === "save")
            Session.save();
        else
            Session.saveProjectAs(wanted.destination, wanted.zip, false);
    }

    function record() {
        verify(SettingsProof.write(mailbox, "outcome.json", JSON.stringify({
            error: Session.lastError, modified: Session.project.modified, place: Session.openedProjectLocation()
        })), "The outcome is written for the test");
    }

    function saves(action) {
        start(action);
        tryVerify(() => settled(), 15000, "The save ends");
        record();
    }

    function check_save() { saves("save"); }
    function check_link() { saves("link"); }
    function check_copy() { saves("copy"); }

    // Every button in sight that says it stops something, whatever holds it.
    function stops() {
        return Probe.objectsWithProperty(app, "text").filter(item =>
            /^(Stop|Cancel)\b/.test(String(item.text)) && item.visible === true && item.enabled === true &&
            typeof item.clicked === "function" && Ui.exposed(item));
    }

    function check_interrupt() {
        const before = stops();
        start("copy");
        let stop;
        tryVerify(() => {
            settle();
            stop = stops().find(item => !before.includes(item));
            return stop !== undefined || settled();
        }, 10000, "The copying save goes on or ends");
        const held = SettingsProof.fileObservation(mailbox, "receipt");
        verify(held.exists, "The save had reached the held file");
        verify(stop !== undefined, "A save that copies many files offers Stop while it copies");
        mouseClick(stop);
        verify(SettingsProof.write(mailbox, "release", "go"), "The held file is let go after Stop");
        tryVerify(() => settled(), 15000, "The stopped save ends");
        record();
    }
}
