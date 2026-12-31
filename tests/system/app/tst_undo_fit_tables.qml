// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/SaveOutcome.js" as SaveOutcome

TestCase {
    id: test
    name: "UndoFitTables"
    when: windowShown
    readonly property url folder: Probe.referenceUrl("project")
    readonly property var reports: ["results.csv", "results_experiments.csv"]

    function cleanup() { Session.closeProject(); }

    function open() {
        verify(Session.openProject(folder), "The actual project opens: " + Session.lastError);
        tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project), 15000,
                  "The measured project is ready for its ordinary fit");
        return Session.project;
    }

    function value() {
        const cell = Session.project.parameterNamed("lbco.cell.length_a");
        verify(cell, "The measured fit owns the authored cell length");
        return cell.value;
    }

    function resultBytes(names = reports, directory = folder) {
        return names.map(name => {
            const file = SettingsProof.fileObservation(directory, "analysis/" + name);
            verify(!file.error, "The actual result file can be read: " + name + " " + (file.error ?? ""));
            return file.exists ? file.base64 : null;
        });
    }

    function finishFit() {
        const fit = Session.project.fit;
        const running = createTemporaryObject(spy, this, {target: fit, signalName: "runningChanged"});
        verify(running && running.valid, "The ordinary fit's admission is observable");
        fit.start();
        tryVerify(() => running.count > 0 && !fit.running && fit.outcome !== "", 30000,
                  "The ordinary fit starts and publishes a terminal outcome");
        verify(fit.outcome !== "failed" && fit.results.count > 0, "The fit publishes its measured result: " + fit.status);
    }

    function fit(previous = null) {
        finishFit();
        tryVerify(() => reports.every((name, index) => {
            const file = SettingsProof.fileObservation(folder, "analysis/" + name);
            return file.exists && file.text.endsWith("\n") && file.text.trim().split("\n").length > 1
                && (previous === null || file.base64 !== previous[index]);
        }), 12000, "Both of this fit's complete tables are written before they are sampled");
        return resultBytes();
    }

    function goBack(project, startingValue) {
        tryVerify(() => project.canUndo && project.undoBlocked === "", 10000,
                  "Undo is available after the adopted measured fit");
        project.undo();
        tryVerify(() => !project.calculating && value() === startingValue, 10000,
                  "Undo actually restores the intended model before checking the tables");
    }

    function save(project, message) {
        // The fit writes its tables before its finishing callback returns.
        let nextTurn = false;
        Qt.callLater(() => { nextTurn = true; });
        tryVerify(() => nextTurn && !project.calculating && project.undoBlocked === "", 10000,
                  "The live project is ready for an ordinary Save");
        SaveOutcome.verifySave(test, Session, () => Session.save(), message);
        tryVerify(() => !project.modified && project.undoBlocked === "", 15000,
                  "Save has finished before checking the files on disk");
    }

    function test_undo_first_fit_removes_both_tables() {
        const project = open();
        const start = value();
        compare(resultBytes(), [null, null], "There is no fit record in the new project");
        fit();
        verify(value() !== start, "The first fitted cell is distinct from its start");
        goBack(project, start);
        tryCompare(project.fit.results, "count", 0, 10000, "The first fit is gone from the live model");
        compare(resultBytes(), [null, null], "Undo of the first fit removes both tables before Save");
    }

    function test_two_fits_restore_their_own_tables() {
        const project = open();
        const first = fit();
        const firstValue = value();
        const second = fit(first);
        const secondValue = value();
        verify(firstValue !== secondValue, "The two accepted fits have distinct cell values");
        const provenance = "file_path,source\nexternal.xy,carried\n";
        verify(SettingsProof.write(folder, "analysis/results-provenance.csv", provenance),
               "An independently authored provenance file sits beside the fit reports");
        goBack(project, firstValue);
        compare(resultBytes(), first, "Undo restores both exact tables of the first accepted fit before Save");
        compare(SettingsProof.text(folder, "analysis/results-provenance.csv"), provenance,
                "Undo leaves the adjacent provenance file byte for byte");
        verify(project.canRedo, "The second measured fit remains available to Redo");
        project.redo();
        tryVerify(() => !project.calculating && value() === secondValue, 10000,
                  "Redo restores the second measured cell");
        compare(resultBytes(), second, "Redo restores both exact tables of the second accepted fit");
        compare(SettingsProof.text(folder, "analysis/results-provenance.csv"), provenance,
                "Redo leaves the adjacent provenance file byte for byte");
        save(project, "Ordinary Save writes the redone project");
        compare(resultBytes(), second, "Save keeps the redone fit's exact tables");
        Session.closeProject();
        open();
        verify(Session.project.fit.results.count > 0 && Math.abs(value() - secondValue) < 1e-5,
               "The saved model reopens with the second fit and its saved cell");
        compare(resultBytes(), second, "Reopening keeps the redone fit's exact tables");
    }

    function test_saved_fit_undo_only_retires_tables_on_save() {
        let project = open();
        const start = value();
        fit();
        save(project, "The measured fit is saved before testing the reopened project");
        const saved = resultBytes();
        const fitted = value();
        verify(saved.every(Boolean) && fitted !== start, "The saved project owns both outputs of a real fit");

        Session.closeProject();
        project = open();
        verify(project.fit.results.count > 0, "Opening the saved project restores its saved fit");
        goBack(project, start);
        compare(project.fit.results.count, 0, "The live fit has been undone");
        Session.closeProject();
        tryVerify(() => Session.project === null, 10000, "The undone project closes without a Save");
        compare(resultBytes(), saved, "Closing without Save keeps the saved project's exact fit tables");

        project = open();
        verify(project.fit.results.count > 0 && Math.abs(value() - fitted) < 1e-5,
               "The saved project also keeps the fitted model after closing without Save");
        goBack(project, start);
        save(project, "Save writes the reopened project after Undo removed its fit");
        compare(resultBytes(), [null, null], "Saving the project without a fit removes its saved fit tables");
        Session.closeProject();
        project = open();
        compare(project.fit.results.count, 0, "The project now reopens without a fitted state");
        compare(resultBytes(), [null, null], "Reopening never brings back the retired saved fit tables");
    }

    function noticeObservers(project) {
        const signals = ["refused", "message"].map(name => createTemporaryObject(spy, this,
            {target: project, signalName: name}));
        verify(signals.every(item => item && item.valid), "The real project's messages and refusals can be read");
        return signals;
    }

    function warnsAboutTables(signals, requireMismatch = true) {
        const reason = requireMismatch
            ? /\b(?:another|different|earlier|previous) fit\b|unknown|not (?:restored|updated|replaced)/i
            : /could not|cannot|not (?:written|replaced)|unknown/i;
        return signals.some(item => item.signalArguments.some(args =>
            /result|table/i.test(args[0]) && reason.test(args[0])));
    }

    function tellParent(name) {
        verify(SettingsProof.write(Probe.referenceUrl(""), name, "ready"), "The app reached " + name);
    }

    function waitForParent(name) {
        tryVerify(() => SettingsProof.fileObservation(Probe.referenceUrl(""), name).exists, 12000,
                  "The parent completed " + name);
    }

    function test_undo_with_unwritable_tables_data() {
        return [{tag: "folder", packed: false}, {tag: "packed", packed: true}];
    }

    function test_undo_with_unwritable_tables(data) {
        const project = open();
        const first = fit();
        const firstValue = value();
        const second = fit(first);
        const signals = noticeObservers(project);
        const receipt = Probe.referenceUrl("");
        tellParent("tables-ready");
        waitForParent("folder-blocked");
        goBack(project, firstValue);
        verify(project.canRedo, "The history operation completed despite the inaccessible tables");
        compare(resultBytes(), second, "Refused table publication leaves both current outputs intact");
        tryVerify(() => warnsAboutTables(signals), 5000, "The user is told that Undo did not restore the fit tables");

        const destination = SettingsProof.childUrl(receipt, data.packed ? "restored.zip" : "restored");
        SaveOutcome.verifySave(test, Session, () => Session.saveProjectAs(destination, data.packed, false),
                               "Save As publishes the held fit in a writable destination");
        compare(resultBytes(), second, "Save As leaves the unwritable source's two files intact");
        Session.closeProject();
        verify(Session.openProject(destination), "The Save As destination reopens: " + Session.lastError);
        tryVerify(() => !Session.project.calculating && Session.project.fit.results.count > 0, 10000,
                  "The destination holds the restored fit after reopening");
        verify(Math.abs(value() - firstValue) < 1e-5, "The destination holds A's fitted model");
        const target = Session.projectDirectoryUrl(Session.project.path);
        const saved = resultBytes(reports, target);
        verify(saved.every((bytes, index) => bytes === first[index]) || saved.every(bytes => bytes === null),
               "The new folder or archive contains A's complete pair or no pair");
    }

    function test_failed_write_does_not_give_redo_the_earlier_tables() {
        const project = open();
        const first = fit();
        const firstValue = value();
        const signals = noticeObservers(project);
        tellParent("tables-ready");
        waitForParent("folder-blocked");
        finishFit();
        const secondValue = value();
        verify(secondValue !== firstValue, "Fit B was adopted despite the result-file write failure");
        tryVerify(() => warnsAboutTables(signals, false), 10000,
                  "The failed publication is reported before retrying history");
        compare(resultBytes(), first, "Only A's known pair remains when B cannot write it");
        tellParent("write-failed");
        waitForParent("folder-writable");

        goBack(project, firstValue);
        compare(resultBytes(), first, "Undo returns to fit A with its own pair");
        signals.forEach(item => item.clear());
        verify(project.canRedo, "Redo can restore the fitted model even though its pair is unknown");
        project.redo();
        tryVerify(() => !project.calculating && value() === secondValue, 10000,
                  "Redo restores B's measured value");
        const after = resultBytes();
        if (after.some(bytes => bytes !== null)) {
            compare(after, first, "Redo can retain A's files only as its unchanged existing pair");
            tryVerify(() => warnsAboutTables(signals), 5000, "Redo warns again if it leaves A's files beside B");
        }
    }

    function test_undo_and_redo_preserve_a_pair_edited_outside_edi() {
        const project = open();
        const first = fit();
        const firstValue = value();
        fit(first);
        const secondValue = value();
        verify(secondValue !== firstValue, "Both history sides hold different fitted values");
        for (const [index, column] of ["fit_result.reduced_chi_square", "fit_result.chi_square"].entries()) {
            const path = "analysis/" + reports[index];
            const lines = SettingsProof.text(folder, path).split("\n");
            const at = lines[0].split(",").indexOf(column);
            const cells = lines[1].split(",");
            verify(at >= 0 && at < cells.length && cells[at] !== "644.125",
                   "The user's edit changes a specific result while retaining its normal CSV shape");
            cells[at] = "644.125";
            lines[1] = cells.join(",");
            verify(SettingsProof.write(folder, path, lines.join("\n")), "The edited table has been saved outside Edi");
        }
        const edited = resultBytes();
        goBack(project, firstValue);
        compare(resultBytes(), edited, "Undo preserves both externally edited tables byte for byte");
        verify(project.canRedo, "Redo of the second fit is available");
        project.redo();
        tryVerify(() => !project.calculating && value() === secondValue, 10000, "Redo restores the measured model");
        compare(resultBytes(), edited, "Redo preserves both externally edited tables byte for byte");
    }

    function test_prepare_saved_fit_for_writer_overlap() {
        const project = open();
        fit();
        save(project, "Save fit A before the interrupted history action");
    }

    function test_undo_and_close_with_active_writer() {
        const project = open();
        verify(project.fit.results.count > 0, "The project opens with the saved fit A");
        const firstValue = value();
        finishFit();
        verify(value() !== firstValue, "Fit B is adopted before Undo");
        waitForParent("writer-parked");
        verify(project.canUndo, "Undo is available while the real file writer is parked");
        project.undo();
        compare(value(), firstValue, "The model has already reverted to A while the writer is still parked");
        tellParent("close-requested");
        Session.closeProject();
        tryVerify(() => Session.project === null, 12000, "The restored project closes without Save");
    }

    function test_scan_tables_survive_history() {
        const project = open();
        finishFit();
        compare(project.fit.scanFitted, 2, "The scan has two completed points");
        const names = ["results.csv", "results_experiments.csv", "results-provenance.csv", "scan-notes.csv",
                       "scan-run.json", "results_intensities.csv", "results_intensity_counts.csv"];
        tryVerify(() => resultBytes(names)[4] !== null, 10000, "The accepted scan writes its run record");
        const before = resultBytes(names);
        verify(before[0] !== null && before[4] !== null, "The scan owns actual results and its run record");
        const title = project.title;
        project.title = "A new title before Undo";
        tryVerify(() => project.title !== title && project.canUndo && project.undoBlocked === "", 10000,
                  "The scan project holds an ordinary independent history step");
        project.undo();
        tryCompare(project, "title", title, 10000, "Ordinary Undo restores the previous title");
        compare(resultBytes(names), before, "Undo leaves the scan's complete result set and record byte-identical");
        verify(project.canRedo, "The scan title change is available to Redo");
        project.redo();
        tryCompare(project, "title", "A new title before Undo", 10000, "Redo restores the authored title");
        compare(resultBytes(names), before, "Redo also leaves all scan outputs byte-identical");
    }

    Component { id: spy; SignalSpy {} }
}
