// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/SaveOutcome.js" as SaveOutcome

TestCase {
    id: test
    name: "RoughnessNotice"
    when: windowShown
    required property url mailbox
    property var inputs
    property var window
    Component { id: application; Main {} }

    function initTestCase() {
        const input = SettingsProof.fileObservation(mailbox, "input.json");
        verify(input.exists, "The app receives the independently authored smooth project");
        inputs = JSON.parse(input.text);
        Preferences.engineThreads = 1;
        window = application.createObject(null, {visible: true, width: 1400, height: 900});
        verify(window !== null, "The production window displays the fit and its messages");
        window.requestActivate();
    }

    function cleanupTestCase() {
        Session.closeProject();
        window.quitting = true;
        window.visible = false;
        window.destroy();
    }

    function coefficientWarnings() {
        return Probe.rows(Session.loadWarnings).map(row => String(row.message)).filter(text =>
            /_surface_roughness\.pitschke_a/.test(text) && /range/.test(text));
    }

    function open(location) {
        verify(Session.openProject(location), "The authored project opens: " + Session.lastError);
        tryVerify(() => Session.project !== null && Session.project.readyForEdit(), 12000,
                  "Opening finishes calculation before inspecting the messages");
    }

    function test_fit_and_reopen_warning() {
        open(inputs.source);
        compare(coefficientWarnings().length, 0,
                "The smooth specimen starts inside the physical coefficient range");
        const fit = Session.project.fit;
        tryCompare(fit, "available", true, 10000, "The ordinary measured fit is available");
        let started = false;
        const observe = () => {
            if (fit.running) {
                started = true;
                compare(coefficientWarnings().length, 0, "The app does not show a trial coefficient warning");
            }
        };
        fit.runningChanged.connect(observe);
        fit.start();
        tryVerify(() => started, 5000, "The real app fit worker starts");
        tryVerify(() => !fit.running && fit.outcome !== "", 20000, "The fit reaches its terminal outcome");
        fit.runningChanged.disconnect(observe);
        compare(fit.outcome, "success", "The smooth fit finishes with an accepted coefficient");
        tryVerify(() => coefficientWarnings().length === 1, 5000,
                  "Completion adds exactly one roughness range message before saving");
        const completed = coefficientWarnings()[0];
        verify(/bank/.test(completed), "The fit message identifies the experiment");
        verify(/pitschke_a\s*=\s*-\d/.test(completed), "The fit message gives the signed coefficient");
        verify(/\[0,\s*1\]/.test(completed), "The fit message gives the physical limits");

        tryVerify(() => ["results.csv", "results_experiments.csv"].every(name => {
            const record = SettingsProof.fileObservation(inputs.source, "analysis/" + name);
            return record.exists && record.text !== "";
        }), 5000, "The fit publishes its result tables before starting the save");
        SaveOutcome.verifySave(this, Session, () => {
            let saved = false;
            let resolved = false;
            tryVerify(() => {
                if (resolved) return true;
                Session.setNextSaveData("linked");
                saved = Session.saveProjectAs(inputs.saved, false, false);
                resolved = saved || Session.saveGoesOn() ||
                    Session.lastError !== "The project cannot be saved while a fit is being finished";
                return resolved;
            }, 5000, "The fit publisher releases Save As after its records are written");
            return saved;
        }, "Save As publishes the fitted coefficient");
        tryCompare(Session.project, "modified", false, 5000, "The accepted fit is saved before reopening");
        Session.closeProject();
        open(inputs.saved);
        tryVerify(() => coefficientWarnings().length === 1, 5000,
                  "The reopened project reports the stored outside value exactly once");
        const reopened = coefficientWarnings()[0];
        verify(/loaded as saved/.test(reopened), "The reopen message identifies the saved value");
        verify(/pitschke_a\s*=\s*-\d/.test(reopened), "The reopen message gives the signed coefficient");
        verify(/\[0,\s*1\]/.test(reopened), "The reopen message repeats the physical limits");
    }
}
