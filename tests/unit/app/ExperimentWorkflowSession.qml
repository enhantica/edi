// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import OnboardingAcceptance 1.0
import EdiOnlineHttpFixture 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render
import "MeasuredLoad.js" as MeasuredLoad

PopupContractSession {
    function workflowFile(name) { return Qt.resolvedUrl("../../fixtures/experiment_workflow/" + name); }
    function typeOf(experiment) {
        return [experiment.sampleFormToken, experiment.beamModeToken, experiment.radiationProbeToken,
                experiment.scatteringTypeToken, experiment.dimensionalityToken, experiment.polarisationToken];
    }
    function measured(experiment) {
        return Probe.rows(experiment.pattern).map(row => [row.x, row.intensityMeas, row.intensityMeasSu]);
    }
    function normalized(value) {
        if (value === null || value === undefined) return null;
        if (typeof value === "number") return Number.isFinite(value) ? value : String(value);
        if (typeof value !== "object") return value;
        if (typeof value.value === "number" && typeof value.free === "boolean")
            return {value:normalized(value.value), free:value.free};
        return null;
    }
    function parameters(experiment) {
        const result = {};
        for (const name of ["instrument", "peak", "peakAsymmetry", "peakBackToBack", "peakGaussian", "peakLorentzian", "peakOther", "absorption", "surfaceRoughness", "extinction", "background", "backgroundTerms", "excludedRegions", "preferredOrientation", "linkedStructures"]) {
            const model = experiment[name];
            if (!model) continue;
            result[name] = Probe.rows(model).map(row => {
                const record = {};
                for (const key of Object.keys(row).sort()) record[key] = normalized(row[key]);
                return record;
            });
        }
        for (const key of ["scale", "cutoffFwhm", "datasetWeight", "backgroundType", "backgroundEstimateMode", "backgroundEstimateMethod", "backgroundEstimateWidth", "backgroundEstimateSmoothness", "backgroundEstimatePoints", "backgroundEstimateTolerance", "backgroundEstimateMaxTerms", "backgroundOrigin"])
            result[key] = normalized(experiment[key]);
        return result;
    }
    function loadWithoutAdjusting(project, start) {
        const previous = project.startedDataLoad();
        const settlements = [];
        const record = (id, loaded) => settlements.push([id, loaded]);
        project.askDataLoadOptions = true;
        project.dataLoadSettled.connect(record);
        try {
            start();
            tryVerify(() => project.startedDataLoad() > previous && project.dataLoadQuestion.active,
                      5000, "The requested observations reach the load options");
            const load = project.startedDataLoad();
            let options;
            tryVerify(() => {
                settle();
                options = Probe.objectsNamed(app, "dataLoad.options").find(item => item.opened);
                return options !== undefined;
            }, 5000, "The user can answer the real load-options dialog");
            for (const name of ["excludedRegions", "background", "scale"]) {
                const step = findChild(options.contentItem, "dataLoad." + name);
                if (step && step.visible && step.checked)
                    click(step);
            }
            const accept = options.standardButton(Dialog.Ok);
            verify(accept.enabled, "The existing essential values are valid for these observations");
            click(accept);
            tryVerify(() => settlements.length > 0, 5000,
                      "The data request reports its terminal outcome");
            compare(settlements, [[load, true]], "The requested observations are published");
            tryVerify(() => {
                settle();
                return !Probe.objectsNamed(app, "dataLoad.options").some(item => item.visible);
            }, 5000, "The load-options dialog closes before the next request");
        } finally {
            project.dataLoadSettled.disconnect(record);
        }
    }
    function admitFirstObservations(project, file) {
        const experiment = project.currentExperiment;
        experiment.instrument.parameterNamed("setup_wavelength").value = 1.54;
        loadWithoutAdjusting(project, () =>
            verify(project.loadDataInto(experiment, file),
                   "The new row accepts its first measurement request"));
        tryVerify(() => !experiment.calculationOnly && !project.loadingData, 5000,
                  "The first measurements publish before inspecting the measured row");
    }

    function check_menu_state_data() {
        return ["none", "empty", "loaded"].map(tag => ({tag:tag}));
    }
    function check_menu_state(data) {
        resetProject(false);
        const project = Session.project;
        if (data.tag !== "none") {
            verify(project.createExperiment(), "The measured-data target is explicitly created before any load");
            if (data.tag === "loaded") admitFirstObservations(project, workflowFile("replacement.xye"));
        }
        menuAction({page:AppState.Page.Experiment, group:"experiments", action:"experimentWeb"});
        const menu = renderedLoadMenu;
        const items = Array.from({length:menu.count}, (_, row) => menu.itemAt(row));
        for (const name of ["experimentFile", "experimentWeb"])
            verify(items.find(item => item.objectName === "experiments.load." + name).enabled,
                   "Full experiment actions stay available regardless of the current selection");
        menu.close();
        const rowAction = Ui.find(pageItem(), "experiments.loadData.0", true);
        compare(Boolean(rowAction && rowAction.enabled), data.tag === "empty",
                "Only a new experiment offers initial measurement loading");
        const replacement = Ui.find(pageItem(), "experiments.datasets.0", true);
        compare(Boolean(replacement && replacement.enabled && replacement.editable), data.tag === "loaded",
                "Only a measured experiment offers the replacement menu");
    }
    function check_default_creation() {
        resetProject(false);
        const project = Session.project;
        openPage({page:AppState.Page.Experiment, group:"experiments"});
        click(pageControl("experiments.create"));
        const create = Ui.experimentDialog(this, app, "experiments.createDialog");
        compare(["sampleForm", "beamMode", "radiationProbe", "scatteringType"].map(axis => Ui.experimentTypeField(this, create, axis).token),
                ["powder", "constant wavelength", "neutron", "bragg"], "The first Create dialog shows the owner-declared default type");
        click(Ui.dialogButton(create, "experiments.createDialog.create"));
        tryVerify(() => { settle(); return !create.visible; }, 5000, "Accepting the Create dialog releases the experiment page");
        const experiment = project.currentExperiment;
        verify(experiment !== null, "The actual Create experiment action selects its new experiment");
        compare(typeOf(experiment).slice(0, 4), ["powder", "constant wavelength", "neutron", "bragg"],
                "Accepting Create uses the default type shown in its dialog");
        compare(experiment.instrument.parameterNamed("setup_wavelength").value, 1,
                "Every newly created constant-wavelength experiment starts at one angstrom");
        click(pageControl("experiments.type.0"));
        let type = Ui.experimentDialog(this, app, "experiments.typeDialog");
        for (const name of ["sampleForm", "beamMode", "radiationProbe"])
            verify(Ui.experimentTypeField(this, type, name).enabled, "The Type popup remains editable while the experiment has no data");
        type.close();
        tryVerify(() => { settle(); return !type.visible; }, 2000, "The Type popup closes before loading measurements");
        experiment.instrument.parameterNamed("setup_wavelength").value = 1.54;
        MeasuredLoad.run(this, app, project, () =>
            verify(project.loadDataInto(experiment, workflowFile("replacement.xye")), "The new experiment accepts its first measured dataset"), {uncheck: ["excludedRegions", "background", "scale"]});
        tryVerify(() => !experiment.calculationOnly && !project.loadingData, 5000,
                  "The first measurements publish before inspecting the measured row");
        settle();
        click(pageControl("experiments.type.0"));
        type = Ui.experimentDialog(this, app, "experiments.typeDialog");
        for (const name of ["sampleForm", "beamMode", "radiationProbe"])
            verify(!Ui.experimentTypeField(this, type, name).enabled, "Measured data fixes the selected experiment's type selectors");
        type.close();
        tryVerify(() => { settle(); return !type.visible; }, 2000, "The measured type check leaves the shared window ready for the next case");
    }
    function check_no_new_type_group_data() { return ["none", "selected"].map(tag => ({tag:tag})); }
    function check_no_new_type_group(data) {
        resetProject(false);
        if (data.tag === "selected") verify(Session.project.createExperiment(), "The group-removal witness also covers a selected experiment");
        openPage({page:AppState.Page.Experiment, group:"experiments"});
        verify(Ui.find(pageItem(), "newExperimentType", true) === null,
               "The retired New experiment type controls are absent with and without a selection");
        verify(!Render.descendants(pageItem()).some(item => typeof item.text === "string" && item.text === "New experiment type" && Ui.exposed(item)),
               "The retired New experiment type heading is absent from the actual page");
    }
    function prepareReplacement() {
        resetProject(false);
        const project = Session.project;
        verify(project.loadStructure(fixture({file:"easydiffraction/structures/lbco.cif"})), "Replacement inputs use the retained independent LBCO structure");
        verify(project.createExperiment(), "The fresh reference is explicitly created with the same default type");
        admitFirstObservations(project, workflowFile("replacement.xye"));
        const reference = measured(project.currentExperiment);
        verify(project.loadExperiments([fixture({file:"easydiffraction/experiments/lbco_hrpt.edi"})]), "The selected target starts with the retained full experiment and its parameters");
        const held = project.currentExperiment;
        held.name = "held-experiment";
        const wavelength = held.instrument.parameterNamed("setup_wavelength");
        const broadening = held.peak.parameterNamed("broad_gauss_u");
        verify(wavelength !== null && broadening !== null, "The parameter witness includes real wavelength and profile inputs");
        wavelength.value = 1.79;
        broadening.value = 0.231;
        held.datasetWeight = 1.37;
        compare(wavelength.value, 1.79, "The retained target uses a non-default wavelength before replacement");
        compare(broadening.value, 0.231, "The retained target uses a non-default profile parameter before replacement");
        verify(project.currentExperimentIndex > 0, "Replacement exercises a selected experiment after another row");
        const description = project.description;
        const editedDescription = "An independent edit before replacing the measurements";
        project.description = editedDescription;
        verify(project.canUndo, "The description has its own earlier Undo step");
        return {index:project.currentExperimentIndex, count:project.experiments.count,
                old:measured(held), type:typeOf(held), parameters:parameters(held),
                input:held.text.inputText, reference:reference, description, editedDescription};
    }
    function proveReplacement(before) {
        const project = Session.project;
        tryVerify(() => !project.calculating && Probe.datasetReady(project), 5000,
                  "The selected row publishes its replacement data and projection");
        const current = project.currentExperiment;
        compare(project.experiments.count, before.count, "Replacement adds no experiment");
        compare(project.currentExperimentIndex, before.index, "Replacement keeps the selected row");
        compare(current.name, "held-experiment", "Replacement retains the experiment name");
        compare(typeOf(current), before.type, "Replacement retains all type axes");
        compare(parameters(current), before.parameters, "Replacement keeps the numerical inputs");
        compare(measured(current), before.reference, "Replacement matches the independent first load");
        const replacementText = current.text.inputText;
        compare(project.description, before.editedDescription, "Replacement preserves the earlier description edit");
        verify(project.canUndo, "Replacing measured data leaves the earlier Undo step available");
        project.undo();
        tryVerify(() => !project.calculating, 5000, "Undo finishes publishing the earlier edit");
        compare(project.description, before.description, "Undo takes back the earlier description edit");
        compare(project.experiments.count, before.count, "Undo retains both experiments");
        compare(project.currentExperimentIndex, before.index, "Undo retains the selected experiment");
        compare(typeOf(project.currentExperiment), before.type, "Undo preserves the type");
        compare(parameters(project.currentExperiment), before.parameters, "Undo preserves the numerical inputs");
        compare(measured(project.currentExperiment), before.reference, "Undo preserves the replacement observations");
        compare(project.currentExperiment.text.inputText, replacementText, "Undo preserves the replacement experiment body");
    }
    function replacementQuestion() {
        let dialog;
        tryVerify(() => {
            settle();
            dialog = Probe.objectsNamed(app, "datasets.replaceData").find(item => item.opened);
            return dialog !== undefined;
        }, 5000, "The app asks before replacing data that Undo cannot restore");
        compare(dialog.title, "Replace measured data");
        return dialog;
    }
    function check_replace_model() {
        const before = prepareReplacement();
        const project = Session.project;
        const start = () => verify(!project.loadDataInto(project.currentExperiment, workflowFile("replacement.xye")),
                                  "Replacement waits for the user's answer before starting");
        start();
        click(replacementQuestion().standardButton(Dialog.Cancel));
        compare(measured(project.currentExperiment), before.old, "Cancel retains all original observations");
        compare(parameters(project.currentExperiment), before.parameters, "Cancel retains the numerical inputs");
        compare(project.currentExperiment.text.inputText, before.input, "Cancel retains the original experiment body");
        loadWithoutAdjusting(project, () => {
            start();
            click(replacementQuestion().standardButton(Dialog.Ok));
        });
        proveReplacement(before);
    }
    function replacementAction(index, actionName) {
        openPage({page:AppState.Page.Experiment, group:"experiments"});
        compare(Session.project.currentExperimentIndex, index, "The requested row still owns replacement");
        click(pageControl("experiments.datasets." + Session.project.currentExperimentGroup));
        let menu;
        tryVerify(() => {
            settle();
            menu = Probe.objectsNamed(app, "experiments.load.dataMenu").find(item => item.opened);
            return menu !== undefined;
        }, 3000, "The replacement menu opens from the dataset cell");
        const items = Array.from({length:menu.count}, (_, i) => menu.itemAt(i));
        verify(items.some(item => item.text === "Replace measured data"),
               "The measured row labels the action as replacement");
        const action = items.find(item => item.objectName === "experiments.load.data" + actionName);
        verify(action && action.enabled, "The replacement menu offers " + actionName);
        return action;
    }
    function check_replace_ui_data() { return ["file", "web"].map(tag => ({tag:tag})); }
    function check_replace_ui(data) {
        const before = prepareReplacement();
        const project = Session.project;
        if (data.tag === "web") {
            click(replacementAction(before.index, "Web"));
            click(replacementQuestion().standardButton(Dialog.Ok));
            onlineDialog = findChild(pageItem(), "onlineLoad");
            verify(onlineDialog !== null, "The row opens the actual online dialog");
            tryCompare(onlineDialog, "opened", true, 3000, "The online replacement dialog opens");
            const search = Session.onlineSearch;
            verify(OnlineHttpFixture.attach(search), "Only the online transport is substituted");
            OnlineHttpFixture.clear();
            Session.onlineSources.add();
            Session.onlineSources.setKinds("new-source", ["data"]);
            Session.onlineSources.setUrl("new-source", "https://popup.invalid/" + (++sourceSerial));
            search.sourceId = "new-source";
            const entry = sourceDocument().entries.find(row => row.kind === "data");
            entry.id = "replacement-data";
            entry.files = [{path:"data/replacement.xye", format:"xye"}];
            OnlineHttpFixture.enqueue(200, JSON.stringify({schema:"edi-data-index/1", entries:[entry]}));
            search.setField("id", entry.id);
            search.search();
            tryCompare(search, "busy", false, 3000, "The replacement index search finishes");
            compare(Probe.rows(search.results).map(row => row.id), [entry.id],
                    "The rendered web result identifies the independent replacement file");
            verify(OnlineHttpFixture.enqueueFile(200, workflowFile("replacement.xye")),
                   "The web action receives the independently authored observations");
            loadWithoutAdjusting(project, () => loadResult(0));
            tryCompare(search, "busy", false, 3000, "The web replacement callback completes");
        } else {
            // The local-files source replaces the Text columns menu action.
            click(replacementAction(before.index, "Files"));
            click(replacementQuestion().standardButton(Dialog.Ok));
            let choosers;
            tryVerify(() => {
                choosers = Array.from(SettingsProof.projectFileDialogs(app, false));
                return choosers.length === 1;
            }, 3000, "Replace From file opens exactly one actual chooser");
            const chooser = choosers[0];
            loadWithoutAdjusting(project, () =>
                verify(SettingsProof.chooseProjectLocation(chooser, workflowFile("replacement.xye"), false),
                       "The actual chooser accepts the independently authored observations"));
            tryCompare(chooser, "visible", false, 3000, "The accepted file closes the chooser");
        }
        proveReplacement(before);
    }
    function check_wrong_type_data() { return ["powder-target", "single-crystal-target"].map(tag => ({tag:tag})); }
    function check_wrong_type(data) {
        resetProject(false);
        const project = Session.project;
        verify(project.createExperiment(), "Create a fresh powder target");
        const powderIndex = project.currentExperimentIndex;
        const reflections = Qt.resolvedUrl("../../fixtures/single_crystal/fullprof/sc-neut-cwl_tbti_basic/tbti.int");
        // A successful same-format control proves this is a type refusal, not an unsupported-file escape.
        verify(project.createExperiment(), "The reflection-file control begins with explicit creation");
        verify(project.setExperimentType(project.currentExperimentIndex, "sampleForm", "single crystal"), "The positive reflection control uses its declared sample form");
        admitFirstObservations(project, reflections);
        let file;
        if (data.tag === "powder-target") {
            project.currentExperimentIndex = powderIndex;
            file = reflections;
        } else {
            verify(project.createExperiment(), "Create a fresh single-crystal target");
            verify(project.setExperimentType(project.currentExperimentIndex, "sampleForm", "single crystal"),
                   "Declare the reflection target before the wrong-type attempt");
            file = workflowFile("replacement.xye");
        }
        const held = project.currentExperiment;
        const snapshot = {count:project.experiments.count, index:project.currentExperimentIndex, type:typeOf(held), parameters:parameters(held), data:measured(held), input:held.text.inputText};
        project.loadDataInto(held, file);
        tryVerify(() => !project.loadingData && project.lastError !== "", 5000,
                  "A different-type file settles with a factual refusal");
        compare(project.experiments.count, snapshot.count, "A type refusal leaves the experiment list unchanged");
        compare(project.currentExperimentIndex, snapshot.index, "A type refusal leaves the selection unchanged");
        compare(typeOf(project.currentExperiment), snapshot.type, "A type refusal preserves all type axes");
        compare(parameters(project.currentExperiment), snapshot.parameters, "A type refusal preserves all numerical inputs");
        compare(measured(project.currentExperiment), snapshot.data, "A type refusal preserves every old data point");
        compare(project.currentExperiment.text.inputText, snapshot.input, "A type refusal preserves the complete persisted experiment input");
    }

}
