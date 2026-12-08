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
        for (const name of ["instrument", "peak", "peakAsymmetry", "peakBackToBack", "peakGaussian", "peakLorentzian", "peakOther", "absorption", "extinction", "background", "backgroundTerms", "excludedRegions", "preferredOrientation", "linkedStructures"]) {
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
    function admitFirstObservations(project, file) {
        const experiment = project.currentExperiment;
        project.askDataLoadOptions = true;
        experiment.instrument.parameterNamed("setup_wavelength").value = 1.54;
        const options = experiment.sampleFormToken === "powder"
            ? {uncheck: ["excludedRegions", "background", "scale"]} : {};
        MeasuredLoad.run(this, app, project, () =>
            verify(project.loadDataInto(experiment, file),
                   "The new row accepts its first measurement request"), options);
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
        verify(Ui.find(pageItem(), "experiments.dataMore.0", true) === null,
               "Measured rows have no replacement menu");
    }
    function check_default_creation() {
        resetProject(false);
        const project = Session.project;
        verify(project.setNewExperimentType("sampleForm", "single crystal"), "A legacy pending type is a deliberate escape attempt against the new Create default");
        openPage({page:AppState.Page.Experiment, group:"experiments"});
        click(pageControl("experiments.create"));
        const experiment = project.currentExperiment;
        verify(experiment !== null, "The actual Create experiment action selects its new experiment");
        compare(typeOf(experiment).slice(0, 4), ["powder", "constant wavelength", "neutron", "bragg"],
                "Create always starts with the owner-declared default type instead of a retired pending selector");
        compare(experiment.instrument.parameterNamed("setup_wavelength").value, 1,
                "Every newly created constant-wavelength experiment starts at one angstrom");
        for (const name of ["sampleForm", "beamMode", "radiationProbe"])
            verify(pageControl("experimentType." + name).enabled, "The created experiment's selectors remain editable while it has no data");
        admitFirstObservations(project, workflowFile("replacement.xye"));
        settle();
        for (const name of ["sampleForm", "beamMode", "radiationProbe"])
            verify(!pageControl("experimentType." + name).enabled, "Measured data fixes the selected experiment's type selectors");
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
    function check_replace_model() {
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
        const before = {index:project.currentExperimentIndex, count:project.experiments.count,
                        old:measured(held), type:typeOf(held), parameters:parameters(held),
                        input:held.text.inputText};
        MeasuredLoad.run(this, app, project, () =>
            verify(project.loadDataInto(held, workflowFile("replacement.xye")),
                   "The selected measured row accepts replacement data"),
            {uncheck: ["excludedRegions", "background", "scale"]});
        tryVerify(() => !project.calculating && Probe.datasetReady(project), 5000,
                  "The selected row publishes its replacement data and projection");
        const current = project.currentExperiment;
        compare(project.experiments.count, before.count, "Replacement adds no experiment");
        compare(project.currentExperimentIndex, before.index, "Replacement keeps the selected row");
        compare(current.name, "held-experiment", "Replacement retains the experiment name");
        compare(typeOf(current), before.type, "Replacement retains all type axes");
        compare(parameters(current), before.parameters, "Replacement keeps the numerical inputs");
        compare(measured(current), reference, "Replacement matches the independent first load");
        project.undo();
        compare(project.experiments.count, before.count, "Undo retains both experiments");
        compare(typeOf(project.currentExperiment), before.type, "Undo restores the type");
        compare(parameters(project.currentExperiment), before.parameters, "Undo restores the numerical inputs");
        compare(measured(project.currentExperiment), before.old, "One Undo restores all previous observations");
        compare(project.currentExperiment.text.inputText, before.input, "Undo restores the saved experiment body");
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
