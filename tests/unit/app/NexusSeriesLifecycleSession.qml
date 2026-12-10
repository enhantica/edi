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

    function acceptLinkedSeries(project) {
        let dialog;
        tryVerify(() => {
            settle();
            dialog = Probe.objectsNamed(app, "datasets.fileSeries").find(item => item.opened);
            return dialog !== undefined;
        }, 5000, "The selected HDF5 file reaches the actual series choice");
        compare(dialog.patterns, 12, "The choice counts all twelve authored patterns");
        verify(dialog.asScan, "The ordinary choice loads the file as a sequential scan");
        const copy = findChild(dialog.contentItem, "datasets.fileSeries.copy");
        verify(copy !== null && copy.visible && copy.enabled, "The active series offers an explicit storage choice");
        if (copy.checked)
            click(copy);
        compare(dialog.copy, false, "The data stays linked to its HDF5 source");
        MeasuredLoad.run(this, app, project, () => click(dialog.standardButton(Dialog.Ok)),
                         {uncheck: ["excludedRegions", "background", "scale"]});
        checkSeries(project, 0);
    }

    function checkSeries(project, row) {
        tryVerify(() => {
            settle();
            return project.scan && project.datasets.count === 12 && project.readyForEdit();
        }, 10000, "The project exposes the complete twelve-pattern sequential scan");
        const expected = Array.from({length: 12}, (_, index) => "twelve-series_" + index);
        compare(Array.from({length: 12}, (_, index) => project.datasets.text(index, "file")), expected,
                "The file keys retain all twelve patterns in their authored order");
        project.currentExperimentIndex = row;
        tryVerify(() => {
            settle();
            const first = Probe.rows(project.currentExperiment.pattern).find(point => point.x === 20);
            return project.currentDatasetIndex === row && Probe.datasetReady(project) &&
                   first !== undefined && first.intensityMeas === 100 + row;
        }, 10000, "The selected pattern exposes its independently authored count");
    }

    function startLocalSeries() {
        resetProject();
        const input = seriesInput();
        const project = Session.project;
        openPage({page: AppState.Page.Experiment, group: "experiments"});
        verify(Session.saveAs(input.project), "The starting experiment has a saved location: " + Session.lastError);
        verify(project.currentExperiment.calculationOnly, "The starting experiment has no measured data");
        const previous = {name: project.currentExperiment.name, file: project.currentExperiment.dataFile,
                          datasets: project.datasets.count};
        pageControl("group.experiments").loadDataFile(project.currentExperiment, input.file);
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

    function check_load_web_series() {
        const input = seriesInput();
        measuredAddressSource();
        const address = onlineControl("field.address");
        address.forceActiveFocus();
        verify(SettingsProof.type(address, input.url), "The ordinary address field accepts the loopback HDF5 URL");
        click(onlineControl("search"));
        tryCompare(onlineDialog.search.results, "count", 1, 5000, "The web address offers the series file");
        const project = Session.project;
        loadResult(0);
        acceptLinkedSeries(project);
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
