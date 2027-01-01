// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0

SaveAsReplaceActor {
    name: "SaveAsEligibility"
    required property var request

    function test_replaced_edi_archive() {
        const name = request.name;
        const original = bytes(name);
        const oldPlace = Session.projectLocation;
        Session.project.description = description;
        tryVerify(() => Session.project.readyForEdit() && Session.project.modified, 5000,
                  "The project has an edit before Save As");
        const picker = choose(request.suffix, "occupied");
        const confirm = newNameQuestion();
        compare(confirm.objectName, "saveAs.replace",
                "The system answer has arrived and edi's own question is open");
        compare(bytes(name), original, "The original archive is still the file in the question");
        verify(SettingsProof.write(request.mailbox, "asked", "edi replacement question open"),
               "The separate writer receives the exact question boundary");
        tryVerify(() => SettingsProof.fileObservation(request.mailbox, "replaced").exists,
                  5000, "The writer installs its different Edi archive before the answer");
        verify(confirm.visible && bytes(name) !== original,
               "The old question stays visible over a destination with different bytes");
        press(button(confirm, /^(Yes|Replace|Overwrite)$/i), "The person answers the old question");
        settled(picker);
        compare(outcome.count, 1, "The old confirmation reaches exactly one outcome");
        compare(outcome.signalArguments[0][0], false, "The old answer cannot approve a different Edi archive");
        compare(Session.projectLocation, oldPlace, "The original project stays open");
        verify(Session.project.modified && Session.lastError !== "", "The user is told and keeps the edit");
    }

    function test_ineligible_archive() {
        const name = request.name;
        if (request.kind === "new-scan-member") {
            tryVerify(() => Session.project.scan && Session.project.datasets.count === 3, 10000,
                      "The original external scan is already open with its three files");
            verify(!SettingsProof.fileObservation(root, name).exists,
                   "The new scan file was not in the original set");
            verify(SettingsProof.write(root, name, request.newCounts),
                   "The scan folder acquires another measured file");
        } else if (request.kind === "project-in-use" || request.kind === "former-measurement") {
            tryVerify(() => Session.project.hasLinkedData() && Session.project.readyForEdit(), 10000,
                      "The open project owns a live link to the independently authored HDF5 input");
            tryVerify(() => {
                const first = Probe.rows(Session.project.currentExperiment.pattern)[0];
                return first && Math.abs(first.intensityMeas - request.firstCount) < 1e-9;
            }, 10000, "The app draws the linked file's independently known first count");
            if (request.kind === "former-measurement") {
                Session.closeProject();
                verify(SettingsProof.write(source, "experiments/bank.edi", request.original),
                       "The same project removes the HDF5 link");
                verify(Session.openProject(source) && !Session.project.hasLinkedData(),
                       "The project is reopened without the former measurement");
            }
        }
        const oldPlace = Session.projectLocation;
        Session.project.description = description;
        tryVerify(() => Session.project.readyForEdit() && Session.project.modified, 5000,
                  "The open project has a real pending edit to save");
        Session.setNextSaveData("linked");
        const picker = openPicker(request.suffix, request.copy);
        submitName(name);
        // A platform picker may ask about the name, even when edi must refuse the file.
        tryVerify(() => decision() || outcome.count > 0, 5000,
                  "The chosen existing file reaches a decision");
        const confirmation = decision();
        if (confirmation)
            press(button(confirmation, /^(Yes|Replace|Overwrite)$/i), "The person approves the name");
        settled(picker);
        compare(outcome.count, 1, "The refused request ends exactly once");
        compare(outcome.signalArguments[0][0], false, "An ineligible file cannot be replaced");
        compare(Session.projectLocation, oldPlace, "A rejected replacement keeps the current project");
        verify(Session.project.modified && Session.lastError !== "",
               "The user is told and can save the same edit elsewhere");
    }
}
