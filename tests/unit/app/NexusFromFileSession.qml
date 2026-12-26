// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import Qt.labs.folderlistmodel
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad
import "RenderedTable.js" as Render

OnlineLoadSession {
    SignalSpy { id: folderStatus; signalName: "statusChanged" }

    function fixtureInputs() {
        const input = SettingsProof.fileObservation(mailbox, "nexus.json");
        verify(input.exists, "The chooser test uses independently written HDF5 arrays");
        return JSON.parse(input.text);
    }

    function chooseFile(input, file) {
        resetProject(false);
        const project = Session.project;
        verify(project.createExperiment(), "NeXus / HDF5 starts with a selected powder experiment");
        const action = menuAction({ page: AppState.Page.Experiment, group: "experiments", action: "dataFile" });
        const chooser = Probe.objectsWithProperty(app, "selectedFile").find(
            item => item.fileMode !== undefined && /load measured/i.test(item.title));
        verify(chooser !== undefined, "The load group owns the measured-data chooser");
        chooser.currentFolder = input.directory;
        click(action);
        tryCompare(chooser, "visible", true, 3000, "The local-files source opens the real measured-data chooser");
        tryVerify(() => findChild(app, "fileDialogListView") !== null, 3000,
                  "The chooser exposes its file list");
        const list = findChild(app, "fileDialogListView");
        const model = list.model;
        folderStatus.target = model;
        folderStatus.clear();
        if (model.status !== FolderListModel.Ready)
            folderStatus.wait(3000);
        tryCompare(model, "status", FolderListModel.Ready, 3000,
                   "The chooser's folder model has finished listing the input folder");
        folderStatus.target = null;
        const index = model.indexOf(file);
        verify(index >= 0, "The chooser lists the independent NeXus input under its active filter");
        list.positionViewAtIndex(index, ListView.Contain);
        tryVerify(() => list.itemAtIndex(index) !== null, 3000, "The chooser renders the requested input row");
        click(list.itemAtIndex(index));
        tryVerify(() => String(chooser.selectedFile) === file, 3000,
                  "The chooser publishes the exact NeXus file selected from its ready list");
        return {project, chooser};
    }

    function check_nexus_formats() {
        const input = fixtureInputs();
        const {chooser} = chooseFile(input, input.single);
        // Before: the NeXus menu hint repeated the extensions. After: they are in the chooser.
        verify(chooser.nameFilters.includes("NeXus / HDF5 (*.nxs *.nx5 *.h5 *.hdf5 *.hdf)"),
               "The file type list shows the complete NeXus family");
        verify(chooser.nameFilters[0].startsWith("All supported files (") &&
               chooser.nameFilters[0].includes("*.nxs"),
               "The aggregate filter opens first and also admits NeXus files");
        chooser.reject();
    }

    function seriesQuestion() {
        const dialogs = Probe.objectsWithProperty(app, "opened").filter(
            item => item.opened && item.contentItem && typeof item.standardButton === "function");
        for (const dialog of dialogs) {
            const footer = dialog.footer ? Render.descendants(dialog.footer) : [];
            const controls = Render.descendants(dialog.contentItem).concat(footer).filter(
                    item => item.visible && typeof item.clicked === "function" && typeof item.text === "string");
            const first = controls.find(item => /\bfirst\b/i.test(item.text));
            // The whole-file choice now describes a scan instead of naming a fitting mode.
            const series = controls.find(item => item.objectName === "datasets.fileSeries.all");
            if (first && series)
                return {dialog, first, series};
        }
        return null;
    }

    function settleLoad(project, asScan, storageAlreadyChosen) {
        tryVerify(() => {
            settle();
            return project.dataLoadQuestion.active || !project.currentExperiment.calculationOnly;
        }, 5000, "The chosen NeXus route starts the normal measured-data load");
        if (project.dataLoadQuestion.active) {
            const dialog = findChild(app, "dataLoad.options");
            tryVerify(() => dialog && dialog.opened, 3000, "The measured options are visible before inspecting storage");
            const copy = findChild(dialog.contentItem, "dataLoad.copy");
            compare(Boolean(copy && copy.visible), !storageAlreadyChosen,
                    "Only a single-pattern file with no earlier question asks about copy in Load measured data");
            MeasuredLoad.confirm(this, app, {uncheck: ["excludedRegions", "background", "scale"]});
        }
        tryVerify(() => {
            settle();
            return project.scan === asScan && !project.currentExperiment.calculationOnly;
        }, 5000, "The measured NeXus data is published in the selected experiment mode");
    }

    function check_nexus_load_data() {
        return ["series", "first", "single"].map(tag => ({tag}));
    }

    function check_nexus_load(data) {
        const input = fixtureInputs();
        const single = data.tag === "single";
        const asScan = data.tag === "series";
        const file = single ? input.single : input.series;
        const {project, chooser} = chooseFile(input, file);
        const initialMessages = Probe.rows(Session.loadWarnings).map(row => row.message);
        chooser.accept();
        tryCompare(chooser, "visible", false, 3000, "The file selection closes after being accepted");

        if (single) {
            compare(seriesQuestion(), null, "A rank-one NeXus signal needs no series question");
        } else {
            // The old direct load reaches the measured-data options without offering this choice.
            tryVerify(() => {
                settle();
                return seriesQuestion() !== null || project.dataLoadQuestion.active;
            }, 3000, "Accepting a rank-two NeXus signal must reach its load question");
            const question = seriesQuestion();
            verify(question !== null, "The series question offers both all patterns and first pattern only");
            const choice = asScan ? question.series : question.first;
            click(choice);
            const copy = findChild(question.dialog.contentItem, "datasets.fileSeries.copy");
            verify(copy && copy.visible && copy.enabled,
                   "The pattern dialog owns the copy choice for whichever pattern option is selected");
            if (question.dialog.opened && choice.checked) {
                const ok = question.dialog.standardButton(Dialog.Ok);
                verify(ok && ok.enabled, "An offered choice can be confirmed");
                click(ok);
            }
        }

        settleLoad(project, asScan, !single);
        compare(seriesQuestion(), null, "Loading completes without another series question");
        const expected = asScan ? input.patterns : input.patterns.slice(0, 1);
        compare(project.experiments.count, expected.length, "The experiment table has one row per requested pattern");
        const pattern = () => Probe.rows(project.currentExperiment.pattern).map(row => [row.x, row.intensityMeas]);
        for (let index = 0; index < expected.length; ++index) {
            if (asScan) {
                project.currentExperimentIndex = index;
                const wanted = JSON.stringify(expected[index]);
                tryVerify(() => project.currentExperimentIndex === index && Probe.datasetReady(project)
                          && JSON.stringify(pattern()) === wanted,
                          5000, "The ordinary dataset route displays the selected point's independent pattern");
            } else {
                compare(pattern(), expected[index], "The loaded pattern has the independently written axis and intensities");
            }
        }
        if (data.tag === "first") {
            const messages = Probe.rows(Session.loadWarnings).filter(row => !initialMessages.includes(row.message));
            verify(messages.some(row => /\bfirst\b/i.test(row.message) && /\b(pattern|dataset)\b/i.test(row.message)),
                   "Messages tells the user that only the first pattern was loaded");
        }
    }
}
