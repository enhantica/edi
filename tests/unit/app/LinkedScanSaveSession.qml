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

    // What the app says, in its own list of messages: when the project is open, and after the save.
    property var openedWith: []
    function messages() {
        return Probe.rows(Session.loadWarnings).map(row => row.message);
    }

    function start(action) {
        openedWith = messages();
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

    function record(tried) {
        verify(SettingsProof.write(mailbox, "outcome.json", JSON.stringify({
            tried, opened: openedWith, messages: messages(),
            error: Session.lastError, modified: Session.project.modified, place: Session.projectLocation,
            title: Session.project.title, fitted: Session.project.fit.canReset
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

    // Undo of the last change, whether a save came after it or not.
    function check_undo() {
        verify(Session.project.canUndo, "There is a change to undo");
        Session.project.undo();
        tryVerify(() => settled(), 5000, "Undo ends");
        record();
    }

    // Each dataset is shown once: its own file is read and its points are there.
    function check_visit() {
        check_open();
        const project = Session.project;
        for (let index = 0; index < input().files; ++index) {
            project.currentExperimentIndex = index;
            tryVerify(() => settled() && project.currentDatasetIndex === index && Probe.datasetReady(project), 5000,
                      "Dataset " + index + " opens with its own data");
        }
        record();
    }

    // Reset fits, then a save at another place, then Undo of the change made before the save.
    function check_reset() {
        const project = Session.project;
        verify(project.fit.canReset, "The scan has results to remove");
        project.fit.reset();
        tryVerify(() => settled() && !project.fit.canReset, 5000, "Reset fits removes the results");
        start("link");
        tryVerify(() => settled(), 15000, "The save ends");
        verify(!Session.lastError && project.canUndo, "The save ends well and the change before it can be undone: " + Session.lastError);
        project.undo();
        tryVerify(() => settled(), 5000, "Undo ends");
        record();
    }

    // Every button in sight that says it stops something, whatever holds it.
    function stops() {
        const buttons = new Set(Probe.objectsWithProperty(app, "text").concat(Probe.objectsWithProperty(app, "valueText")));
        return Array.from(buttons).filter(item =>
            (/^(Stop|Cancel)\b/.test(String(item.text)) || /^(Stop|Cancel)\b/.test(String(item.valueText))) && item.visible === true && item.enabled === true &&
            typeof item.clicked === "function" && Ui.exposed(item));
    }

    // An edit and a second save, tried once while the first save copies.
    property var tried: null
    Timer {
        id: meanwhile

        interval: 10
        repeat: true
        onTriggered: {
            if (!SettingsProof.fileObservation(mailbox, "receipt").exists)
                return;
            meanwhile.stop();
            Session.project.title = "Edited meanwhile";
            tried = {title: Session.project.title, saved: Session.save() === true};
        }
    }

    function check_meanwhile() {
        tried = null;
        meanwhile.start();
        start("copy");
        meanwhile.stop();
        verify(tried !== null, "The edit and the second save were tried while the save copied");
        tryVerify(() => settled(), 15000, "The copying save ends");
        record(tried);
    }

    // Presses Stop as soon as the save shows it: a save may take the whole call that started it.
    property var shownBefore: []
    property bool stopPressed: false
    Timer {
        id: watcher

        interval: 10
        repeat: true
        onTriggered: {
            const stop = stops().find(item => !shownBefore.includes(item));
            if (stop === undefined || !SettingsProof.fileObservation(mailbox, "receipt").exists)
                return;
            watcher.stop();
            stopPressed = true;
            mouseClick(stop);
        }
    }

    function check_interrupt() {
        // The app's own status bar holds Stop. Elsewhere it stays away: with it, Reset fits asks first.
        asksInStatusBar = true;
        settle();
        shownBefore = stops();
        stopPressed = false;
        watcher.start();
        start("copy");
        tryVerify(() => stopPressed || settled(), 10000, "The copying save goes on or ends");
        watcher.stop();
        verify(SettingsProof.fileObservation(mailbox, "receipt").exists, "The save had begun to read the files");
        verify(stopPressed, "A save that copies many files offers Stop while it copies");
        tryVerify(() => settled(), 15000, "The stopped save ends");
        asksInStatusBar = false;
        record();
    }
}
