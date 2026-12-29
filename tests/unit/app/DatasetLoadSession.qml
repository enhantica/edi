// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import OnboardingAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render
import "MeasuredLoad.js" as MeasuredLoad

ExperimentWorkflowSession {
    function cleanup() {
        for (const dialog of Probe.objectsWithProperty(app, "objectName").filter(item => item.objectName === "datasets.choice" && item.visible)) dialog.reject();
        settle();
        cleanupOnlineControls();
    }
    property var datasetInputs
    function prepareDatasets() {
        resetProject(false);
        const project = Session.project;
        verify(project.createExperiment(), "Batch loading begins from an explicitly created experiment");
        project.currentExperiment.instrument.parameterNamed("setup_wavelength").value = 1.79;
        project.currentExperiment.peak.parameterNamed("broad_gauss_u").value = 0.231;
        const file = SettingsProof.fileObservation(mailbox, "datasets.json");
        verify(file.exists, "Batch inputs are independently authored plain data files");
        datasetInputs = JSON.parse(file.text);
        return project;
    }
    function selectedDatasetReady(project, index) {
        if (project.currentExperimentIndex !== index || project.calculating || !Probe.datasetReady(project)) return false;
        const rows = Probe.rows(project.experiments);
        const expected = decodeURIComponent(String(datasetInputs.files[index]).split("/").pop());
        return rows[index] !== undefined && rows[index].file === expected;
    }
    function selectDataset(project, index) {
        project.currentExperimentIndex = index;
        tryVerify(() => selectedDatasetReady(project, index), 5000,
                  "The requested dataset identity completes its own asynchronous read and projection");
    }
    function choice() {
        let dialog;
        tryVerify(() => {
            dialog = Probe.objectsWithProperty(app, "objectName").find(item => item.objectName === "datasets.choice" && item.visible);
            settle();
            return dialog !== undefined && dialog.opened;
        }, 3000, "The ordinary multi-file loader opens its dataset choice dialog");
        return dialog;
    }
    function askDatasetChoice() {
        openPage({page:AppState.Page.Experiment, group:"experiments"});
        pageControl("group.experiments").askDatasets(Session.project.currentExperiment, datasetInputs.files);
        return choice();
    }
    function check_dataset_defaults() {
        prepareDatasets();
        const dialog = askDatasetChoice();
        compare(dialog.asScan, datasetInputs.files.length > 5, "Separate experiments default through five files; a scan defaults above five");
        compare(dialog.copy, datasetInputs.files.length <= 20 && datasetInputs.bytes <= 50*1024*1024, "Copy defaults on only through twenty files and fifty MiB, including each exact boundary");
        // Before: the labels prescribed Joint or Sequential fitting. After: they describe the data layout.
        compare(["separate", "scan", "series"].map(key => Ui.find(dialog.contentItem, "datasets." + key)?.text),
                ["One experiment per file", "One experiment, the files as a scan",
                 "One experiment per file name pattern, each a scan"],
                "The three choices describe how files become experiments");
        const copy = Ui.find(dialog.contentItem, "datasets.copy");
        verify(copy !== null && copy.visible, "Copy or link remains available for either dataset organization");
        dialog.reject();
    }
    function check_dataset_separate() {
        const project = prepareDatasets();
        const selected = project.currentExperiment;
        const setup = parameters(selected);
        const reference = [];
        for (const file of datasetInputs.files) {
            project.currentExperimentIndex = 0;
            verify(project.duplicateExperiment(), "Each independent reference copies the selected experiment setup");
            MeasuredLoad.run(this, app, project, () =>
                verify(project.loadDataInto(project.currentExperiment, file), "Each reference uses the ordinary single-file data reader"), {uncheck: ["excludedRegions", "background", "scale"]});
            reference.push(measured(project.currentExperiment));
        }
        for (let index = project.experiments.count-1; index > 0; --index) project.removeExperiment(index);
        project.currentExperimentIndex = 0;
        const before = {count:project.experiments.count, data:measured(selected), setup:parameters(selected)};
        MeasuredLoad.run(this, app, project, () =>
            verify(project.loadDatasets(selected, datasetInputs.files, false, true), "The separate route admits the independently authored files"), {uncheck: ["excludedRegions", "background", "scale"]});
        compare(project.experiments.count, before.count + datasetInputs.files.length, "Separate loading adds exactly one experiment per file");
        // Before: separate files selected Joint. After: Analysis starts in Single.
        compare(project.analysis.fittingMode, "single", "Loading separate experiments leaves Analysis in Single");
        for (let index = 0; index < datasetInputs.files.length; ++index) {
            project.currentExperimentIndex = before.count + index;
            compare(measured(project.currentExperiment), reference[index], "Each batch dataset equals its ordinary single-file load into a copied experiment");
            compare(parameters(project.currentExperiment), setup, "Every batch experiment retains the selected numerical setup");
            compare(project.currentExperiment.name, "sample" + index, "Every batch experiment is named after its independent input file");
        }
        project.undo();
        compare(project.experiments.count, before.count, "One Undo removes the entire separate-data batch");
        project.currentExperimentIndex = 0;
        compare(parameters(project.currentExperiment), before.setup, "Batch Undo preserves the selected template setup");
        compare(measured(project.currentExperiment), before.data, "Batch Undo preserves its previous measured data");
    }
    function check_single_batch_fit_data() {
        return [{tag: "ordinary"}, {tag: "replace-scan"}];
    }
    function check_single_batch_fit(data) {
        const project = prepareDatasets();
        verify(project.createStructure(), "The fit witness supplies an actual structure to the template");
        if (project.currentExperiment.linkedStructures.count === 0)
            project.currentExperiment.linkedStructures.append();
        const scale = project.currentExperiment.scale;
        verify(scale !== null, "The template is linked to its actual structure");
        scale.value = 0;
        scale.free = false;
        const choices = {uncheck: ["excludedRegions", "background", "scale"]};
        if (data.tag === "replace-scan") {
            MeasuredLoad.run(this, app, project, () =>
                verify(project.loadDatasets(project.currentExperiment, datasetInputs.files, true, false),
                       "The project first loads an actual scan"), choices);
            verify(project.scan, "The fit witness will replace a scan");
        }
        MeasuredLoad.run(this, app, project, () =>
            verify(project.loadDatasets(project.currentExperiment, datasetInputs.files, false, true),
                   "The authored files load as separate experiments"), choices);
        verify(!project.scan, "One experiment per file leaves an ordinary multi-experiment project");
        // Separate loading formerly selected a coupled fit. The first Fit on each file now uses Single.
        compare(project.analysis.fittingMode, "single", "The first Fit starts from Single after separate loading");
        const witnesses = [];
        for (let index = 0; index < datasetInputs.files.length; ++index) {
            project.currentExperimentIndex = index + 1;
            const experiment = project.currentExperiment;
            tryVerify(() => !project.calculating && project.readyForEdit(), 8000,
                      "The selected file is ready for its background setup");
            experiment.backgroundEstimateMode = "manual";
            experiment.backgroundType = "polynomial";
            const terms = experiment.backgroundTerms;
            if (terms.count === 0)
                terms.append();
            const constant = Probe.rows(terms)[0];
            verify(terms.count === 1 && constant?.order === 0,
                   "Each file has exactly its own constant background parameter");
            const coefficient = constant.coef;
            coefficient.value = 1;
            coefficient.free = true;
            const rows = datasetInputs.rows[index];
            const weight = rows.reduce((total, row) => total + 1 / (row[2] * row[2]), 0);
            const mean = rows.reduce((total, row) => total + row[1] / (row[2] * row[2]), 0) / weight;
            const chi = rows.reduce((total, row) => total + ((row[1] - mean) / row[2]) ** 2, 0);
            witnesses.push({index: index + 1, mean, su: Math.sqrt(chi / ((rows.length - 1) * weight))});
        }
        for (let index = 0; index < witnesses.length; ++index) {
            const witness = witnesses[index];
            project.currentExperimentIndex = witness.index;
            tryVerify(() => !project.calculating && project.fit.available, 8000,
                      "The actual Fit is available for the shown experiment in Single");
            let finished = 0, refusal = "";
            const record = () => ++finished;
            const refused = message => refusal = message;
            project.fit.finished.connect(record);
            project.fit.refused.connect(refused);
            try {
                project.fit.start();
                tryVerify(() => finished === 1 || refusal !== "" || project.fit.outcome === "failed",
                          15000, "Fit reaches a terminal result for the shown experiment");
            } finally {
                project.fit.finished.disconnect(record);
                project.fit.refused.disconnect(refused);
            }
            verify(finished === 1 && project.fit.outcome === "success",
                   "Fit succeeds in Single for this experiment: " + refusal + " / " + project.lastError);
            const coefficient = Probe.rows(project.currentExperiment.backgroundTerms).find(term => term.order === 0)?.coef;
            verify(coefficient !== undefined, "Each fitted experiment retains its own background parameter");
            fuzzyCompare(coefficient.value, witness.mean, 1e-4, "Each fit obtains its own weighted mean");
            fuzzyCompare(coefficient.uncertainty, witness.su, 1e-4,
                         "Each fit uses its own residual variance instead of a pooled covariance");
            if (index + 1 < witnesses.length) {
                project.currentExperimentIndex = witnesses[index + 1].index;
                const untouched = Probe.rows(project.currentExperiment.backgroundTerms).find(term => term.order === 0)?.coef;
                verify(untouched !== undefined, "The next experiment still has its own background parameter");
                compare(untouched.value, 1, "The preceding Fit leaves the other experiment unchanged");
            }
        }
    }

    function check_dataset_scan() {
        const project = prepareDatasets();
        MeasuredLoad.run(this, app, project, () =>
            verify(project.loadDatasets(project.currentExperiment, datasetInputs.files, true, false), "A scan may link its independently authored files outside the project"), {uncheck: ["excludedRegions", "background", "scale"]});
        tryCompare(project, "scan", true, 5000, "The scan choice creates a declared scan");
        compare(project.analysis.fittingMode, "single", "The scan starts in single mode until the user chooses sequential");
        compare(project.experiments.count, datasetInputs.files.length, "The Experiments table lists every scan dataset");
        for (let index = 0; index < datasetInputs.files.length; ++index) {
            selectDataset(project, index);
            compare(measured(project.currentExperiment), datasetInputs.rows[index], "Every scan row retains its independently specified x, y and uncertainty");
        }
        selectDataset(project, project.templateIndex);
        verify(Session.save(), "A linked scan saves through the ordinary project path");
        const folder = project.path;
        verify(folder !== undefined && folder !== "", "The linked project exposes its saved ordinary folder");
    }
    function check_dataset_template() {
        const project = prepareDatasets();
        MeasuredLoad.run(this, app, project, () =>
            verify(project.loadDatasets(project.currentExperiment, datasetInputs.files, true, false), "The template witness starts with an external linked scan"), {uncheck: ["excludedRegions", "background", "scale"]});
        tryCompare(project, "scan", true, 5000, "The template scan is published before its rows are used");
        selectDataset(project, project.templateIndex);
        const old = project.templateIndex;
        const next = old === 0 ? 1 : 0;
        selectDataset(project, next);
        compare(measured(project.currentExperiment), datasetInputs.rows[next], "The new template starts from the requested independent dataset after its view is ready");
        verify(project.useAsTemplate(next), "A different dataset can become the initial single-fit template");
        compare(project.templateIndex, next, "Use as template moves the mark to the chosen dataset");
        compare(project.analysis.fittingMode, "single", "Changing the template never enables sequential mode implicitly");
        project.undo();
        compare(project.templateIndex, old, "One Undo restores the original scan template");
    }
    function check_linked_prepare() {
        const project = prepareDatasets();
        MeasuredLoad.run(this, app, project, () =>
            verify(project.loadDatasets(project.currentExperiment, datasetInputs.files, true, false), "The reopen witness links a folder outside the project"), {uncheck: ["excludedRegions", "background", "scale"]});
        tryCompare(project, "scan", true, 5000, "The linked scan is fully published before it is saved");
        selectDataset(project, project.templateIndex);
        project.includeDataOnSave = "linked";
        compare(project.includeDataOnSave, "linked", "The relocation witness explicitly retains external links instead of relying on the small-data default");
        verify(Session.save(), "The linked project persists through the ordinary save path: " + Session.lastError);
        verify(SettingsProof.write(mailbox, "linked-project.json", JSON.stringify({path:project.path})), "The external relocation actor receives the actual saved project path");
        Session.closeProject();
    }
    function check_linked_reopen() {
        const saved = JSON.parse(SettingsProof.fileObservation(mailbox, "linked-project.json").text);
        verify(Session.openProject("file://" + saved.path), "A saved project opens while its linked folder is missing");
        verify(Session.project.missingDataFolder !== "", "The missing linked folder is marked without preventing project opening");
        verify(Session.project.locateDataFolder(datasetInputs.moved), "Locate folder restores the externally moved dataset folder");
        compare(Session.project.missingDataFolder, "", "Locate folder clears the missing-data marker");
        selectDataset(Session.project, 0);
        compare(measured(Session.project.currentExperiment), datasetInputs.rows[0], "Relocation preserves every independently authored measured value");
    }
    function check_included_prepare() {
        const project = prepareDatasets();
        MeasuredLoad.run(this, app, project, () =>
            verify(project.loadDatasets(project.currentExperiment, datasetInputs.files, true, false), "The include-data roundtrip starts with the same external scan inputs"), {uncheck: ["excludedRegions", "background", "scale"]});
        tryCompare(project, "scan", true, 5000, "The include-data scan is published before its explicit save choice");
        selectDataset(project, project.templateIndex);
        project.includeDataOnSave = "all";
        compare(project.includeDataOnSave, "all", "The include-data witness explicitly chooses Include all");
        verify(Session.save(), "Include all saves an independent copy through the ordinary save path: " + Session.lastError);
        verify(SettingsProof.write(mailbox, "included-project.json", JSON.stringify({path:project.path})), "The include-data actor retains the actual saved project folder");
        Session.closeProject();
    }
    function check_included_reopen() {
        const saved = JSON.parse(SettingsProof.fileObservation(mailbox, "included-project.json").text);
        verify(Session.openProject("file://" + saved.path), "Included data reopen after the original external folder has moved");
        compare(Session.project.missingDataFolder, "", "Include all leaves no dependency on the removed external folder");
        for (let index = 0; index < datasetInputs.files.length; ++index) {
            selectDataset(Session.project, index);
            compare(measured(Session.project.currentExperiment), datasetInputs.rows[index], "Every included dataset preserves every independently authored x, y and uncertainty");
        }
    }
    function check_save_policy() {
        const loaded = prepareDatasets();
        MeasuredLoad.run(this, app, loaded, () =>
            verify(loaded.loadDatasets(loaded.currentExperiment, datasetInputs.files, true, false), "The save policy starts with external linked datasets"), {uncheck: ["excludedRegions", "background", "scale"]});
        tryCompare(loaded, "scan", true, 5000, "The linked scan is published before its save policy is chosen");
        compare(loaded.includeDataOnSave, "linked", "Choosing a link while loading keeps it linked for this session");
        selectDataset(loaded, loaded.templateIndex);
        verify(Session.save(), "The temporary link choice saves the scan with its original links");
        const path = loaded.path;
        verify(Session.openProject("file://" + path), "Reopening ends the temporary link choice without setting a preference");
        const project = Session.project;
        verify(project !== loaded && project.scan, "The fresh project still opens the linked scan");
        AppState.open(AppState.Page.Project);
        settle();
        const page = Ui.page(app);
        click(pageControl("sideBar.tab.settings"));
        const pane = Ui.selectSidebarTab(this, page, "settings");
        const group = findChild(pane, "group.save_data");
        verify(group !== null, "The Project Settings pane contains Data on save");
        if (group.collapsed)
            click(Ui.target(group));
        Ui.expandGroup(this, Probe, app, "group.save_data", true);
        const selector = findChild(pane, "project.includeDataOnSave");
        verify(selector && Ui.exposed(selector) && selector.enabled, "Data on save exposes a real usable selector");
        const options = ["Include all data", "Keep linked data linked", "Ask on every save"];
        compare(Array.from({length:selector.count}, (_, index) => selector.textAt(index)), options,
                "The save policy offers all, linked only and ask");
        const small = datasetInputs.files.length <= 20 && datasetInputs.bytes <= 50*1024*1024;
        compare(selector.currentText, options[small ? 0 : 1], "Include-data defaults obey the same twenty-file and fifty-MiB boundaries as Copy");
        if (!datasetInputs.warning) return;
        selector.currentIndex = 0;
        selector.activated(0);
        const plan = project.saveDataPlan(false, true, false);
        compare(plan.mode, "all", "The warning witness explicitly includes the linked data");
        compare(plan.linkedBytes, datasetInputs.bytes, "The plan counts the independently sized linked files");
        verify(SettingsProof.write(mailbox, "save-plan.json", JSON.stringify({path: project.path})),
               "The host identifies the original linked project");
    }

    function check_save_warning_reference() {
        verify(Session.save(), "The unpadded reference uses the same ordinary Save as the warning");
        Session.closeProject();
        verify(Session.project === null, "The reference project is closed before restoring its linked inputs");
    }

    function check_save_warning() {
        const receipt = JSON.parse(SettingsProof.fileObservation(mailbox, "save-plan.json").text);
        verify(Session.openProject("file://" + receipt.path), "The boundary Save reopens the original linked project");
        settle();
        const plan = Session.project.saveDataPlan(false, true, false);
        compare(plan.mode, "all", "The saved preference still includes the original linked data");
        compare(plan.linkedBytes, datasetInputs.bytes, "The boundary Save still has the original independent links");
        compare(plan.bytes, receipt.target, "The authored carried file puts the complete save at the exact test size");
        compare(plan.files, receipt.files, "The plan counts the additional carried file exactly once");
        const warns = receipt.target > 100 * 1024 * 1024;
        const saved = Session.save();
        settle();
        const dialog = findChild(app, "save.dataChoice");
        tryCompare(dialog, "opened", warns, 3000, "Save warns only above a hundred MiB of planned output");
        compare(saved, !warns, "An ordinary save publishes immediately below the limit and waits for an answer above");
        if (!warns) return;
        compare(dialog.bytes, receipt.target, "The warning quotes the independently targeted output size");
        compare(dialog.files, receipt.files, "The warning includes the added carried file");
        verify(Ui.text(dialog.contentItem).includes("Keep the data linked instead?"), "The warning asks which linked data to keep");
        const actions = ["linked", "copy", "cancel"].map(name => findChild(dialog, "save.dataChoice." + name));
        verify(actions.every(item => item && Ui.exposed(item) && item.enabled), "The large-save warning provides all three usable decisions");
        compare(actions.map(item => item.text), ["Keep linked", "Copy anyway", "Cancel"]);
        click(actions[2]);
    }

}
