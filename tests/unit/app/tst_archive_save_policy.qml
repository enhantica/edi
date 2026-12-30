// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "SaveOutcome.js" as SaveOutcome

TestCase {
    id: test
    name: "ArchiveSavePolicy"
    when: windowShown

    readonly property string results: "analysis/results.csv"
    readonly property string laterPoint: "experiments/scan/02.xy"

    function workingFolder() {
        return Session.projectDirectoryUrl(Session.project.path);
    }

    function settledProject() {
        tryVerify(() => Session.hasProject && !Session.project.calculating &&
                  Probe.datasetReady(Session.project), 10000, "The opened scan has its real selected dataset");
    }

    function fittedArchive() {
        const fixture = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/correlations/scan-sequential"));
        verify(Session.openProject(fixture), "The test starts on its own copy of an authored scan");
        settledProject();
        verify(Session.project.fit.available, "The authored scan is fit-ready before the experiment");
        Session.project.fit.startAnswered(false);
        tryVerify(() => !Session.project.fit.running && Session.project.fit.scanFitted === 2,
                  12000, "Both real scan points finish before saving the original archive");
        const rows = SettingsProof.text(workingFolder(), results);
        const point = SettingsProof.text(workingFolder(), laterPoint);
        verify(rows.includes("01.xy") && rows.includes("02.xy") && point.length > 0,
               "The fitted source contains both result rows and the exact later measurements");
        const archive = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "fitted.zip");
        SaveOutcome.verifySave(test, Session, () => Session.saveProjectAs(archive, true, false),
                               "The intact fitted project is saved through the real archive route");
        open(archive);
        tryCompare(Session.project.fit, "scanFitted", 2, 10000, "Opening the archive loads both previously saved fit rows");
        compare(SettingsProof.text(workingFolder(), results), rows, "Both result rows open byte for byte before cleanup");
        compare(SettingsProof.text(workingFolder(), laterPoint), point, "The later measured member opens byte for byte before cleanup");
        return {archive, rows, point};
    }

    function open(archive) {
        Session.closeProject();
        verify(Session.openProject(archive), "The actual Session reopens the archive");
        settledProject();
    }

    function saveResult() {
        const outcomes = [];
        const record = ok => outcomes.push(ok);
        Session.deferredSaveSettled.connect(record);
        try {
            const saved = Session.save();
            if (saved || !Session.saveGoesOn())
                return saved;
            tryVerify(() => outcomes.length > 0, 5000, "Plain Save reports its final outcome");
            compare(outcomes.length, 1, "The deferred Save has one final outcome");
            return outcomes[0];
        } finally {
            Session.deferredSaveSettled.disconnect(record);
        }
    }

    function cleanup() {
        if (Session.project && Session.project.fit.running) {
            Session.project.fit.cancel();
            tryCompare(Session.project.fit, "running", false, 10000, "The real fit has stopped before teardown");
        }
        Session.closeProject();
    }

    function test_in_place_save_protects_the_fitted_archive_data() {
        return [
            {tag: "measured-member", missing: laterPoint},
            {tag: "fit-results", missing: results}
        ];
    }

    function test_in_place_save_protects_the_fitted_archive(data) {
        const earlier = fittedArchive();
        const before = SettingsProof.projectArchiveBytes(earlier.archive);
        verify(before.length > 0, "The original fitted archive is published on disk");
        verify(SettingsProof.remove(workingFolder(), data.missing), "The cleaner removes the named working member");
        Session.project.name = "rescued-scan-edit";
        for (let attempt = 1; attempt <= 3; ++attempt) {
            Session.clearError();
            verify(!saveResult(), "Plain Save refuses missing " + data.missing + " on attempt " + attempt);
            const refusal = Session.lastError.replace(/\\/g, "/");
            verify(refusal.includes(data.missing), "Each refusal identifies the missing member: " + refusal);
            if (attempt === 1) {
                verify(refusal.includes("kept as it is") && refusal.includes("under a new name"),
                       "The first refusal tells the user the archive was kept and offers a new name: " + refusal);
                if (data.missing === results)
                    verify(refusal.includes("Reset fits"), "The first refusal also offers the deliberate Reset fits");
            }
            compare(SettingsProof.projectArchiveBytes(earlier.archive), before,
                    "Each refusal leaves the fitted archive byte for byte");
        }

        if (data.missing !== results)
            return;
        const priorMessages = Probe.rows(Session.loadWarnings).map(row => row.message);
        const rescued = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "rescued.zip");
        SaveOutcome.verifySave(test, Session, () => Session.saveProjectAs(rescued, true, false),
                               "Save As publishes the remaining project under its fresh name");
        const added = Probe.rows(Session.loadWarnings).filter(row => !priorMessages.includes(row.message));
        verify(added.some(row => row.severity === "information"
                                && row.message.replace(/\\/g, "/").includes(results)),
               "Save As tells the user which fitted results the new project cannot include");
        compare(SettingsProof.projectArchiveBytes(earlier.archive), before,
                "Saving under the new name leaves the prior fitted archive byte for byte");
        open(rescued);
        compare(Session.project.name, "rescued-scan-edit", "The new name preserves the user's edit");
        verify(!Object.keys(SettingsProof.projectFolderBytes(workingFolder())).includes(results),
               "The new archive does not invent replacement fit results");
        compare(SettingsProof.text(workingFolder(), laterPoint), earlier.point,
                "The new archive preserves the authored measurements");
    }

    function test_reset_keeps_swept_results_out_of_the_next_archive() {
        const earlier = fittedArchive();
        const folder = workingFolder();
        verify(SettingsProof.remove(folder, results), "The cleaner removed the already saved results from the working folder");
        const project = Session.project;
        verify(project.fit.canReset, "The loaded fitted scan offers the real Reset action");
        const asked = [];
        const agree = (id, name) => {
            asked.push(name);
            if (name === "statusBar.fit.resetDialog")
                Qt.callLater(() => project.answerOneWay(id, true));
        };
        project.oneWayAsked.connect(agree);
        try {
            project.fit.reset();
            tryCompare(project.fit, "scanFitted", 0, 5000, "Confirming Reset clears all stored fit rows");
            compare(asked, ["statusBar.fit.resetDialog"], "The test confirms only the actual Reset fits question");
        } finally {
            project.oneWayAsked.disconnect(agree);
        }
        SaveOutcome.verifySave(test, Session, () => Session.save(), "Plain Save follows the deliberate Reset");
        open(earlier.archive);
        verify(!Object.keys(SettingsProof.projectFolderBytes(workingFolder())).includes(results),
               "Reset results never reappear after saving and reopening");
        compare(Session.project.fit.scanFitted, 0, "The reopened scan offers no fitted point from before Reset");
        compare(SettingsProof.text(workingFolder(), laterPoint), earlier.point, "Reset retains the real scan measurements");
    }
}
