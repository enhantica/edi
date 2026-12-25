// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad

OnlineLinkAddressSession {
    function seriesInput() {
        const record = SettingsProof.fileObservation(mailbox, "series-lifecycle.json");
        verify(record.exists, "The series lifecycle uses the independently generated twelve-pattern source");
        return JSON.parse(record.text);
    }

    function acceptLinkedSeries(project, storageAnswered = false) {
        let dialog;
        tryVerify(() => {
            settle();
            dialog = Probe.objectsNamed(app, "datasets.fileSeries").find(item => item.opened);
            return dialog !== undefined;
        }, 5000, "The selected HDF5 file reaches the actual series choice");
        compare(dialog.patterns, 12, "The choice counts all twelve authored patterns");
        verify(dialog.asScan, "The ordinary choice loads the file as a sequential scan");
        const copy = findChild(dialog.contentItem, "datasets.fileSeries.copy");
        if (storageAnswered) {
            verify(!copy || !copy.visible, "The series keeps the storage answer from the address window");
        } else {
            verify(copy !== null && copy.visible && copy.enabled, "The active series offers an explicit storage choice");
            if (copy.checked)
                click(copy);
        }
        compare(dialog.copy, false, "The data stays linked to its HDF5 source");
        MeasuredLoad.run(this, app, project, () => click(dialog.standardButton(Dialog.Ok)),
                         {uncheck: ["excludedRegions", "background", "scale"]});
        checkSeries(project, 0);
    }

    function checkSeries(project, row, count = 12, level = 100, stem = "twelve-series") {
        tryVerify(() => {
            settle();
            return project.scan && project.datasets.count === count;
        }, 10000, "The project exposes all " + count + " patterns of the selected series");
        const expected = Array.from({length: count}, (_, index) => stem + "_" + index);
        compare(Array.from({length: count}, (_, index) => project.datasets.text(index, "file")), expected,
                "The file keys retain every pattern in its authored order");
        compare(Array.from({length: count}, (_, index) => project.datasets.text(index, "name")), expected,
                "The published dataset names agree with the series keys");
        project.currentExperimentIndex = row;
        tryVerify(() => {
            settle();
            const first = Probe.rows(project.currentExperiment.pattern).find(point => point.x === 20);
            return project.currentDatasetIndex === row && project.readyForEdit() && Probe.datasetReady(project) &&
                   first !== undefined && first.intensityMeas === level + row;
        }, 10000, "The selected pattern exposes its independently authored count");
    }

    function check_prepare_empty_series_project() {
        resetProject();
        openPage({page: AppState.Page.Experiment, group: "experiments"});
        verify(Session.saveAs(seriesInput().project), "The starting experiment has a saved location: " + Session.lastError);
        verify(Session.project.currentExperiment.calculationOnly, "The starting experiment has no measured data");
    }

    function startLocalSeries() {
        check_prepare_empty_series_project();
        const project = Session.project;
        const previous = {name: project.currentExperiment.name, file: project.currentExperiment.dataFile,
                          datasets: project.datasets.count};
        pageControl("group.experiments").loadDataFile(project.currentExperiment, seriesInput().file);
        acceptLinkedSeries(project);
        return previous;
    }

    function check_undo_first_series() {
        const previous = startLocalSeries();
        const project = Session.project;
        checkSeries(project, 8);
        let retired = null;
        const readRetiredRow = () => {
            if (!project.scan) {
                // The list still holds old rows when the scan notification runs, as its QML delegates can see.
                const remaining = project.datasets.count;
                retired = {remaining, file: project.datasets.text(remaining - 1, "file")};
            }
        };
        project.scanChanged.connect(readRetiredRow);
        try {
            verify(project.canUndo, "The first measured-data load is undoable");
            project.undo();
        } finally {
            project.scanChanged.disconnect(readRetiredRow);
        }
        verify(retired !== null && retired.remaining === 12,
               "Undo exercises a row lookup while the old scan rows are still published");
        compare(retired.file, "", "An old row whose scan session ended is safe to read");
        tryVerify(() => !project.scan && project.readyForEdit(), 5000,
                  "Undo returns to a usable ordinary experiment");
        compare(project.datasets.count, previous.datasets, "Undo restores the original dataset listing");
        compare(project.currentExperiment.name, previous.name, "Undo restores the original experiment");
        compare(project.currentExperiment.dataFile, previous.file, "Undo restores the original data source");
        verify(project.currentExperiment.calculationOnly, "Undo of the first series load leaves no measurements");
    }

    function check_prepare_linked_series_save() {
        startLocalSeries();
        verify(Session.project.modified, "The linked load has a new declaration to save");
    }

    function check_save_linked_series() {
        Session.setNextSaveData("linked");
        verify(Session.save(), "Ordinary Save writes the linked series: " + Session.lastError);
        tryCompare(Session.project, "modified", false, 5000, "The series declaration was saved");
    }

    function check_save_local_series_as_copy() {
        startLocalSeries();
        const input = seriesInput();
        Session.setNextSaveData("copy");
        verify(Session.saveProjectAs(input.destination, input.zip, false),
               "Save As with Copy data includes a local HDF5 series: " + Session.lastError);
        Session.closeProject();
    }

    function check_reopen_local_series_copy() {
        verify(Session.openProject(seriesInput().destination), "The self-contained copy opens: " + Session.lastError);
        checkSeries(Session.project, 0);
        checkSeries(Session.project, 11);
    }

    function check_replace_linked_series_same_name() {
        startLocalSeries();
        const project = Session.project;
        checkSeries(project, 3);
        project.title = "An independent retained edit";
        MeasuredLoad.run(this, app, project, () => {
            verify(project.loadDatasets(project.currentExperiment, [seriesInput().replacement], true, false),
                   "Replace loads the other folder's HDF5 series without copying it: " + project.lastError);
        }, {uncheck: ["excludedRegions", "background", "scale"]});
        checkSeries(project, 6, 7, 500);
        verify(project.canUndo, "The preceding title edit remains reachable after replacement");
        project.undo();
        checkSeries(project, 6, 7, 500);
        verify(project.title !== "An independent retained edit",
               "Undo takes back the preceding title edit while the new measurements stay");
        verify(project.modified, "Undo cannot reach the revision saved before data replacement");
    }

    function check_undo_series_for_replay() {
        startLocalSeries();
        const project = Session.project;
        project.undo();
        tryVerify(() => project.readyForEdit() && !project.scan, 5000,
                  "Undo of the first series load restores the calculation-only experiment");
    }

    function check_refuse_series_replay() {
        const project = Session.project;
        verify(typeof project.redo === "function", "The production write door exposes Redo");
        // Redo stays offered: it reads the file again and refuses when that is not the same file (ADR-0149).
        verify(project.canRedo, "Redo of the undone series load stays offered");
        const modified = project.modified;
        const canUndo = project.canUndo;
        project.redo();
        settle();
        verify(project.lastError !== "", "Redo says why it cannot load the series again");
        verify(project.canRedo, "A refused Redo keeps its step for when the source is back");
        compare(project.modified, modified, "Refused Redo preserves the saved revision relation");
        compare(project.canUndo, canUndo, "Refused Redo preserves Undo availability");
        verify(!project.scan && project.currentExperiment.calculationOnly,
               "An invalid Redo source cannot restore retained measured columns");
    }

    function check_replay_series() {
        const project = Session.project;
        verify(typeof project.redo === "function", "The production write door exposes Redo");
        tryCompare(project, "canRedo", true, 5000, "Restoring the original source enables Redo");
        project.redo();
        checkSeries(project, 11);
    }

    function check_move_linked_series() {
        startLocalSeries();
        let project = Session.project;
        checkSeries(project, 3);
        project.title = "Edit on a shown dataset";
        const input = seriesInput();
        Session.setNextSaveData("linked");
        verify(Session.saveProjectAs(input.destination, false, false),
               "Save As moves the linked project to a different directory depth: " + Session.lastError);
        project = Session.project;
        checkSeries(project, 7);
        verify(project.canUndo, "Save As preserves the template edit");
        project.undo();
        settle();
        compare(project.currentDatasetIndex, 7, "Undo preserves the point displayed after the original edit");
        checkSeries(project, 7);
        verify(project.title !== "Edit on a shown dataset", "Undo restores the template without changing the shown point");
        Session.setNextSaveData("linked");
        verify(Session.save(), "The moved project can still save the restored template: " + Session.lastError);
        Session.closeProject();
        verify(Session.openProject(input.destination), "The project opens from the new place: " + Session.lastError);
        checkSeries(Session.project, 11);
    }

    function check_copy_folder_series() {
        const input = seriesInput();
        resetProject();
        verify(Session.openProject(input.project), "The saved D20 witness opens with its own instrument setup");
        openPage({page: AppState.Page.Experiment, group: "experiments"});
        const project = Session.project;
        MeasuredLoad.run(this, app, project, () => {
            verify(project.loadSeriesOfJointFits(project.currentExperiment, input.members, false),
                   "The committed measured files form a series of joint fits: " + project.lastError);
        });
        verify(project.series && project.seriesPointCount === input.points,
               "The initial linked series includes every measured point from both groups");
        Session.setNextSaveData("copy");
        if (input.missing) {
            const previous = Session.openedProjectLocation();
            const modified = project.modified;
            const canUndo = project.canUndo;
            verify(SettingsProof.remove(input.sourceFolder, input.missing),
                   "The last independently authored file disappears after the series is loaded");
            verify(!Session.saveProjectAs(input.destination, input.zip, false),
                   "A missing joint-series file refuses the whole copying save");
            compare(Session.openedProjectLocation(), previous, "The refused move leaves the project at its old place");
            compare(project.modified, modified, "A refused copy preserves the saved revision relation");
            compare(project.canUndo, canUndo, "A refused copy preserves Undo availability");
        } else {
            verify(Session.saveProjectAs(input.destination, input.zip, false),
                   "Copy measured data publishes every joint-series member: " + Session.lastError);
            Session.closeProject();
        }
    }

    function check_reopen_folder_series_copy() {
        const input = seriesInput();
        verify(Session.openProject(input.destination), "The copied series reopens without its old source");
        tryVerify(() => Session.project.series && Session.project.seriesPointCount === input.points,
                  10000, "The published copy still represents all points");
    }

    function check_save_carried_series_source() {
        const input = seriesInput();
        const project = Session.project;
        MeasuredLoad.run(this, app, project, () => {
            verify(project.loadDatasets(project.currentExperiment, [input.file], true, false),
                   "The HDF5 file in the project loads as a linked series: " + project.lastError);
        }, {uncheck: ["excludedRegions", "background", "scale"]});
        checkSeries(project, 0, 7, 500, "seven-series");
        Session.setNextSaveData("linked");
        verify(Session.save(), "The source writes a declaration for the carried series: " + Session.lastError);
        Session.closeProject();
    }

    function check_carried_series_publication_data() {
        return [{tag: "stable", changed: false}, {tag: "changed", changed: true}];
    }

    function check_carried_series_publication(data) {
        const input = seriesInput();
        verify(Session.openProject(input.operationSource), "The project opens with its own HDF5 file: " + Session.lastError);
        const project = Session.project;
        checkSeries(project, 0, 7, 500, "seven-series");
        if (input.report) {
            verify(SettingsProof.write(Session.projectDirectoryUrl(project.path), "reports/staging.html",
                                       "<p>New report " + data.tag + "</p>"),
                   "Report write-back has a new report in the archive's working folder");
        }
        if (data.changed) {
            verify(SettingsProof.write(mailbox, "armed-source.txt", project.path + "/scans/seven-series.h5"),
                   "The actor is armed on the carried HDF5 file before staging starts");
        }
        let accepted, reason;
        if (input.report) {
            reason = Session.writeBackReports();
            accepted = reason === "";
        } else {
            Session.setNextSaveData("linked");
            accepted = Session.saveProjectAs(data.changed ? input.rejected : input.destination, false, false);
            reason = Session.lastError;
        }
        verify(SettingsProof.write(mailbox, "carried-publication.json", JSON.stringify({accepted, reason})),
               "The app records its return status before the host checks the mutation receipt");
        if (!data.changed)
            Session.closeProject();
    }

    function check_load_web_series() {
        const input = seriesInput();
        prepareMeasured();
        const dialog = openAddress("data");
        const [copy] = storageControls(dialog);
        verify(copy.visible && copy.enabled && copy.checked, "A new web address defaults to copying the series");
        click(copy);
        verify(!copy.checked, "The address window accepts an explicit link choice");
        const project = Session.project;
        submitAddress(dialog, input.url);
        acceptLinkedSeries(project, true);
        Session.setNextSaveData("linked");
        verify(Session.saveAs(input.project), "Save As records the web link: " + Session.lastError);
        tryCompare(project, "modified", false, 5000, "The web series is saved before closing");
        Session.closeProject();
    }

    function check_reopen_web_series() {
        verify(Session.openProject(seriesInput().project), "The saved web-linked project opens: " + Session.lastError);
        checkSeries(Session.project, 11);
    }
}
