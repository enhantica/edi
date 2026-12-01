// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import OnboardingAcceptance 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

ExperimentWorkflowSession {
    id: session
    property bool showInstrument: false
    Component {
        id: loadWindow
        ApplicationWindow {
            visible: true
            readonly property Item activeGroup: surface
            Column {
                id: surface
                width: 650
                ExperimentsGroup {
                    width: parent.width
                    project: Session.project
                    pageShown: true
                }
                InstrumentGroup {
                    visible: session.showInstrument
                    experiment: visible && Session.project ? Session.project.currentExperiment : null
                }
            }
            DataLoadOptionsDialog {}
            AppPreferencesDialog {}
        }
    }

    function initTestCase() {
        Session.closeProject();
        OnboardingProbe.startClock();
        app = loadWindow.createObject(null, {width: 1200, height: 900});
        verify(app !== null, "The load controls and dialogs render together in a real window");
        app.requestActivate();
        settle();
        verify(waitForRendering(app.contentItem), "The load window renders before the first case");
    }

    function openPage() {
        settle();
        const group = pageControl("group.experiments");
        if (group.collapsed)
            click(group.titleArea);
        verify(!group.collapsed, "The production Experiments list is visible before choosing an input");
    }

    SignalSpy { id: settled; signalName: "dataLoadSettled" }

    function inputs() {
        const fixture = SettingsProof.fileObservation(mailbox, "inputs.json");
        verify(fixture.exists, "The measured load uses committed D20 observations");
        return JSON.parse(fixture.text);
    }

    function restoreD20(kind) {
        Session.closeProject();
        const path = kind ? inputs().prepared[kind] : inputs().project;
        verify(Session.openProject(path), "The D20 witness opens with its declared setup and known wavelength");
        openPage();
        settled.target = typeof Session.project.dataLoadSettled === "function" ? Session.project : null;
        settled.clear();
        return Session.project;
    }

    function controls(item, propertyName) {
        return Probe.objectsWithProperty(item, propertyName).concat(Render.descendants(item));
    }

    readonly property var steps: ["regions", "background", "scale"]

    function hasStepLabel(text, step) {
        return typeof text === "string" &&
            (step === "regions" ? /excluded regions?/i.test(text) :
             step === "background" ? /background/i.test(text) : /scal(?:e|es|ing)/i.test(text));
    }

    function stepControl(panel, step) {
        const name = step === "regions" ? "excludedRegions" : step;
        return findChild(panel.contentItem, "dataLoad." + name);
    }

    function optionPanel() {
        const panel = findChild(app, "dataLoad.options");
        return panel && panel.visible ? panel : undefined;
    }

    function options() {
        try {
            tryVerify(() => {
                settle();
                return optionPanel() !== undefined;
            }, 5000, "A measured-data route opens the production load-options dialog after reading its inputs");
        } catch (error) {
            const project = Session.project;
            const dialog = findChild(app, "dataLoad.options");
            console.warn("Load state: " + JSON.stringify({ask: project.askDataLoadOptions,
                question: project.dataLoadQuestion, refusal: project.lastError,
                settled: settled.signalArguments, reading: project.readingData,
                visible: dialog && dialog.visible, opened: dialog && dialog.opened}));
            throw error;
        }
        const panel = optionPanel();
        const names = ["Automatic excluded regions", "Automatic background", "Automatic scale"];
        for (let i = 0; i < steps.length; ++i) {
            const box = stepControl(panel, steps[i]);
            verify(box !== null && box.visible, "The dialog renders the automatic " + steps[i] + " checkbox");
            compare(box.text, names[i], "The automatic step uses its plain label on every load");
            verify(box.checked, "Measured loading checks the " + steps[i] + " option by default");
        }
        verify(!labels(panel).some(text => /\b(?:replac\w*|keep\w*)\b/i.test(text) &&
                   steps.some(step => hasStepLabel(text, step))),
               "Automatic option text leaves out Replace and Keep wording");
        return panel;
    }

    function check_fresh_choices() {
        const project = restoreD20("fresh");
        verify(project.currentExperiment.calculationOnly && project.currentExperiment.scale === null,
               "The fresh witness has neither measured data nor a phase scale");
        loadD20(project);
        answer(options(), "Cancel");
    }

    function check_reload_choices_data() {
        const cases = [];
        for (const kind of steps)
            for (const selection of ["checked", "unchecked"])
                cases.push({tag: kind + "-" + selection, kind: kind, checked: selection === "checked"});
        return cases;
    }

    function valueOfStep(experiment, step) {
        const roles = parameters(experiment);
        if (step === "regions")
            return roles.excludedRegions;
        if (step === "background")
            return [roles.backgroundEstimateMode, roles.background];
        return roles.scale;
    }

    function check_reload_choices(data) {
        const project = restoreD20(data.kind);
        const before = snapshotOf(project);
        const held = valueOfStep(project.currentExperiment, data.kind);
        verify(before.measured.length > 0 && before.measured[0][0] === 8,
               "The reload starts from the independently authored earlier observations");
        if (data.kind === "regions")
            compare(held.length, 2, "The prepared region witness has two independently authored intervals");
        else if (data.kind === "background")
            compare(held[1].length, 2, "The prepared background witness has two independently authored points");
        else
            compare(held.value, 0.03125, "The prepared scale witness has its explicitly entered scale");
        loadD20(project);
        const panel = options();
        compare(snapshotOf(project), before, "The open popup leaves the earlier data and values intact until OK");
        if (!data.checked)
            click(stepControl(panel, data.kind));
        answer(panel, "OK");
        waitForD20(project);
        const experiment = project.currentExperiment;
        const actual = valueOfStep(experiment, data.kind);
        if (!data.checked) {
            compare(actual, held, "An unchecked step preserves every earlier " + data.kind + " value");
        } else if (data.kind === "regions") {
            directBeamRegion(experiment);
        } else if (data.kind === "background") {
            compare(actual[0], "auto", "Replacing held points enables automatic background");
            verify(actual[1].length >= 2 && JSON.stringify(actual[1]) !== JSON.stringify(held[1]),
                   "The checked background step computes a new envelope for the observations");
        } else {
            verify(Number.isFinite(actual.value) && actual.value > 0 && actual.value !== held.value,
                   "The checked scale step computes a new finite positive scale for the new data");
        }
        project.undo();
        compare(snapshotOf(project), before, "One Undo restores the data and the prepared values together");
    }

    function loadD20(project) {
        settled.clear();
        verify(project.loadDataInto(project.currentExperiment, inputs().measured),
               "The selected experiment accepts the D20 read request");
    }

    function waitForD20(project) {
        tryCompare(settled, "count", 1, 5000, "One D20 load reaches its settled boundary");
        verify(!project.currentExperiment.calculationOnly && measured(project.currentExperiment).length > 1000,
               "The load installs the full independently recorded D20 pattern");
    }

    function directBeamRegion(experiment) {
        const regions = Probe.rows(experiment.excludedRegions);
        compare(regions.length, 1, "The D20 pattern receives one ordinary excluded region");
        verifyBeamInterval(regions[0]);
        return regions[0];
    }

    function verifyBeamInterval(region) {
        verify(region.start <= 0.0953 && region.end >= 5.2953 && region.end <= 6.096,
               "The D20 interval covers the observed beam and its rising shoulder (observed " +
               region.start + " to " + region.end + ")");
    }

    function estimatedPoints(experiment) {
        return Probe.rows(experiment.background).map(row => [row.position, row.intensity.value]);
    }

    function loadForOrder(project, disabled) {
        loadD20(project);
        const panel = options();
        for (const step of disabled)
            click(stepControl(panel, step));
        answer(panel, "OK");
        waitForD20(project);
    }

    function check_automatic_order() {
        let project = restoreD20("order");
        compare(project.currentExperiment.backgroundEstimateUseModel, "subtract",
                "The order witness makes background estimation sensitive to the phase scale");
        loadForOrder(project, []);
        const combined = estimatedPoints(project.currentExperiment);
        const combinedScale = project.currentExperiment.scale.value;
        const intervals = Probe.rows(project.currentExperiment.excludedRegions);
        compare(intervals.length, 1, "The order witness has one applied exclusion");
        const excluded = intervals[0];
        verify(combined.length >= 2 && combined.every(row => row[0] < excluded.start || row[0] > excluded.end),
               "Automatic background anchors lie outside the just-detected interval");

        project = restoreD20("order");
        loadForOrder(project, ["background", "scale"]);
        verify(project.estimateBackground(), "The standalone Background Estimate runs after the region-only load");
        compare(estimatedPoints(project.currentExperiment), combined,
                "The combined load estimates the background as if the regions were installed first");
        const initialScale = project.currentExperiment.scale.value;
        project.currentExperiment.linkedStructures.estimateScale();
        verify(project.currentExperiment.scale.value !== initialScale,
               "The standalone Scale Estimate changes the held scale after the background");
        fuzzyCompare(project.currentExperiment.scale.value, combinedScale, 1e-9 * combinedScale,
                     "The combined scale matches the standalone estimate made after the background");

        project = restoreD20("order");
        loadForOrder(project, ["regions", "scale"]);
        const unmasked = estimatedPoints(project.currentExperiment);
        verify(unmasked.some(row => row[0] >= excluded.start && row[0] <= excluded.end),
               "Without the region the estimator anchors on the excluded portion of the D20 pattern");

        project = restoreD20("order");
        loadForOrder(project, ["background"]);
        verify(project.estimateBackground(), "The reverse-order control estimates after scale has changed");
        const reversed = estimatedPoints(project.currentExperiment);
        verify(reversed.length !== combined.length || reversed.some((row, i) =>
                   Math.abs(row[0] - combined[i][0]) > 1e-8 || Math.abs(row[1] - combined[i][1]) > 1e-6),
               "Scale-before-background produces a different envelope for this measured pattern");
    }

    function check_refused_options() {
        const project = restoreD20("all");
        const before = snapshotOf(project);
        loadD20(project);
        const panel = options();
        compare(settled.count, 0, "Reading the data and showing the question does not settle the load");
        const proposed = panel.question.regions[0];
        verify(proposed !== undefined, "The D20 read proposes an exclusion for the refusal control");
        verify(project.applyDataLoad({excludedRegions: true, background: true, scale: true,
            regions: [{file: proposed.file, start: proposed.end, end: proposed.start}]}),
            "The load boundary receives the invalid choices even when invoked outside the form");
        compare(settled.count, 0, "Submitting choices returns before the terminal publication signal");
        tryCompare(settled, "count", 1, 5000, "A refused options transaction settles exactly once");
        compare(settled.signalArguments[0][1], false, "The settled outcome names the refused load");
        compare(snapshotOf(project), before, "A refused option preserves the earlier observations, values and Undo");
    }

    function check_preserved_auto_background() {
        const project = restoreD20("auto-background");
        const earlier = valueOfStep(project.currentExperiment, "background");
        compare(earlier[0], "auto", "The reload starts from an Auto background and its pre-existing estimate");
        verify(earlier[1].length > 0, "The retained-background control starts with a nonempty estimate");
        loadForOrder(project, ["background"]);
        tryCompare(project, "calculating", false, 5000, "The new pattern finishes its normal live calculation");
        compare(valueOfStep(project.currentExperiment, "background"), earlier,
                "Declining Auto background preserves its mode and points through calculation on the new data");
    }

    function check_empty_manual_background() {
        const project = restoreD20();
        const before = valueOfStep(project.currentExperiment, "background");
        const scale = project.currentExperiment.scale.value;
        compare(before, ["manual", []], "The scale witness starts from an empty manual background");
        loadForOrder(project, ["background"]);
        compare(valueOfStep(project.currentExperiment, "background"), before,
                "The checked scale step cannot seed any point into the declined manual background");
        verify(project.currentExperiment.scale.value !== scale, "The scale calculation actually runs in this load");
    }

    function check_copied_series() {
        const project = restoreD20();
        const before = snapshotOf(project);
        const root = inputs().project;
        const copy = "scans/series/beam-1.xye";
        verify(!SettingsProof.fileObservation(root, copy).exists, "The project owns no staged series copy initially");
        verify(project.loadSeriesOfJointFits(project.currentExperiment, inputs().series, true),
               "The series route accepts a two-group batch with copying requested");
        const panel = options();
        compare(panel.question.experiments.length, 2, "The series question covers both proposed experiments");
        compare(snapshotOf(project), before, "A staged series owns no live edit while the question is open");
        compare(settled.count, 0, "A series with an open question is still unsettled");
        verify(SettingsProof.fileObservation(root, copy).exists, "Reading the series staged a real copy in the project");
        answer(panel, "Cancel");
        tryCompare(settled, "count", 1, 5000, "A cancelled series reports its terminal outcome");
        compare(settled.signalArguments[0][1], false, "Cancel settles the series as unloaded");
        verify(!SettingsProof.fileObservation(root, copy).exists, "Cancel deletes the staged series copy");
        compare(snapshotOf(project), before, "Cancel preserves the original one-experiment project and Undo");
    }

    function check_mixed_wavelength() {
        resetProject(false);
        const project = Session.project;
        verify(project.createExperiment(), "The mixed batch starts from an explicitly created template");
        verify(project.setExperimentType(project.currentExperimentIndex, "sampleForm", "single crystal"),
               "Both files can load as single-crystal CW reflections");
        openPage();
        settled.target = Session.project;
        settled.clear();
        const header = Qt.resolvedUrl("../../fixtures/single_crystal/fullprof/sc-neut-cwl_tbti_basic/tbti.int");
        verify(project.loadDatasets(project.currentExperiment, [header, inputs().reflection], false, false),
               "The batch combines FullProf header calibration and a bare reflection list");
        const panel = options();
        compare(panel.essentials.length, 1, "The mixed batch asks once for the missing wavelength");
        compare(panel.essentials[0].files, ["uncalibrated.hkl"],
                "Only the file with no header is named by the wavelength question");
        const entry = findChild(panel.contentItem, "dataLoad.essential." + panel.essentials[0].item);
        verify(entry !== null, "The missing essential value is editable in the popup");
        compare(Number(entry.text), 1, "The new experiment starts with its prefilled placeholder value");
        entry.text = "1.43";
        answer(panel, "OK");
        tryCompare(settled, "count", 1, 5000, "The batch publishes its calibrated experiments together");
        const values = Probe.rows(project.experiments).map(row =>
            row.experiment.instrument.parameterNamed("setup_wavelength").value).sort();
        compare(values, [0.793, 1, 1.43], "The answer goes only to the bare file and keeps the independent FullProf header");
    }

    function check_invalid_region_unchecked() {
        const project = restoreD20("regions");
        const previous = valueOfStep(project.currentExperiment, "regions");
        loadD20(project);
        const panel = options();
        const field = findChild(panel.contentItem, "dataLoad.region.0.start");
        verify(field !== null, "The proposed D20 start is editable through the production dialog");
        field.text = "12";
        field.editingFinished();
        verify(!panel.acceptable, "An inverted checked region prevents confirmation");
        click(stepControl(panel, "regions"));
        verify(panel.acceptable, "A declined region cannot prevent confirmation");
        answer(panel, "OK");
        waitForD20(project);
        compare(valueOfStep(project.currentExperiment, "regions"), previous,
                "Confirmation with regions off preserves the previous intervals");
    }

    function answer(panel, label) {
        const button = panel.standardButton(label === "OK" ? Dialog.Ok : Dialog.Cancel);
        verify(button !== null && button.visible, "The measured-data options expose the " + label + " action");
        click(button);
        tryVerify(() => optionPanel() === undefined, 3000, "The response closes the measured-data options");
    }

    function snapshotOf(project) {
        const experiment = project.currentExperiment;
        return {count: project.experiments.count, index: project.currentExperimentIndex,
                input: experiment.text.inputText,
                measured: experiment.calculationOnly ? [] : measured(experiment),
                roles: parameters(experiment), undo: project.canUndo};
    }

    function dataAction(project, name, replacing) {
        const row = project.currentExperimentIndex;
        const rowAction = replacing ? "experiments.dataMore." : "experiments.loadData.";
        click(pageControl(rowAction + row));
        let menu;
        tryVerify(() => {
            settle();
            menu = Probe.objectsNamed(app, "experiments.load.dataMenu").find(item => item.opened);
            return menu !== undefined;
        }, 3000, "The selected experiment opens its measured-data menu");
        const action = Array.from({length: menu.count}, (_, index) => menu.itemAt(index))
            .find(item => item.objectName === "experiments.load." + name);
        verify(action !== undefined, "The measured-data menu exposes the requested route");
        return action;
    }

    function openMeasured(project, route) {
        const file = inputs().measured;
        if (route === "web") {
            click(dataAction(project, "dataWeb", false));
            onlineDialog = findChild(pageItem(), "onlineLoad");
            verify(onlineDialog !== null, "The measured-data route opens the actual web loader");
            tryCompare(onlineDialog, "opened", true, 3000, "The collection loader is ready before search");
            const search = onlineDialog.search;
            search.setField("id", "lbco-hrpt-xye");
            search.search();
            tryCompare(search, "busy", false, 3000, "The offline fixture search has finished");
            result("lbco-hrpt-xye", "Data");
            loadResult(0);
        } else if (route === "batch") {
            verify(project.loadDatasets(project.currentExperiment, [file, inputs().second], false, false),
                   "The batch load reads two distinct files as separate experiments");
        } else {
            const replacing = route === "replace";
            const chooser = Probe.objectsWithProperty(app, "selectedFile").find(
                item => /load measured data/i.test(item.title));
            verify(chooser !== undefined && !chooser.visible,
                   "The measured-data chooser is available before its route is opened");
            chooser.currentFolder = inputs().directory;
            chooser.selectedFile = file;
            click(dataAction(project, "dataFile", replacing));
            tryCompare(chooser, "visible", true, 3000, "The real menu opens the prepared chooser");
            compare(String(chooser.selectedFile), file, "The chooser carries the requested input file");
            chooser.accept();
            tryCompare(chooser, "visible", false, 3000, "The file selection closes before options");
        }
    }

    function check_cancel_options_data() {
        return ["file", "web", "batch", "replace"].map(tag => ({tag: tag}));
    }

    function check_cancel_options(data) {
        const replacing = data.tag === "replace";
        const project = restoreD20(replacing ? "all" : undefined);
        const original = snapshotOf(project);
        if (replacing) {
            verify(!project.currentExperiment.calculationOnly && original.measured[0][0] === 8,
                   "Replacement starts with the independently authored earlier measured data");
            project.currentExperiment.name = "earlier-scan";
            verify(project.canUndo, "A real edit exists in the history before Cancel");
        }
        const before = snapshotOf(project);
        openMeasured(project, data.tag);
        const panel = options();
        compare(snapshotOf(project), before, "The pending options do not publish measured data or another edit");
        if (data.tag === "web")
            verify(!labels(panel).some(text => /^(?:radiation(?: probe)?|probe)\b/i.test(text)),
                   "The collection's explicit neutron metadata does not prompt for radiation");
        answer(panel, "Cancel");
        compare(snapshotOf(project), before, "Cancel retains the selected experiment, measurements and Undo history");
        if (replacing) {
            project.undo();
            compare(snapshotOf(project), original, "The first Undo still reaches the earlier edit after cancelled Replace");
        }
    }

    function check_apply_batch() {
        const project = restoreD20();
        const simulation = project.currentExperiment;
        verify(simulation.calculationOnly, "The starting D20 setup is a simulation, even with its full angle grid");
        const before = snapshotOf(project);
        openMeasured(project, "batch");
        const panel = options();
        compare(project.experiments.count, before.count, "The pending batch publishes no experiment");
        compare(panel.question.regions.length, 1, "The batch offers the beam proposal only for D20");
        const proposal = panel.question.regions[0];
        verify(proposal.file.endsWith("/d20.xye"),
               "The suggested exclusion names the measured D20 file");
        answer(panel, "OK");
        tryCompare(settled, "count", 1, 5000, "The two inputs settle as one batch");
        compare(project.experiments.count, before.count + 2,
                "One confirmation adds both separate experiments and keeps the selected setup");
        const loaded = Probe.rows(project.experiments).map(row => row.experiment);
        verify(loaded.includes(simulation) && simulation.calculationOnly,
               "The original calculation-only setup stays separate from the two measured members");
        const patterns = loaded.filter(experiment => !experiment.calculationOnly).map(experiment =>
            ({experiment, observed: measured(experiment)}));
        compare(patterns.length, 2, "Exactly two members carry measured observations after confirmation");
        const beam = patterns.find(({observed}) => observed.length > 1000 &&
            observed[0][0] === 0.0953 && observed[0][1] === 4085.802 && observed[0][2] === 27.899);
        const ordinary = patterns.find(({observed}) => observed.length === 3 &&
            observed[0][0] === 18 && observed[0][1] === 51 && observed[0][2] === 3);
        verify(beam && ordinary, "Each measured member matches its own first input observation");
        compare(ordinary.observed, [[18, 51, 3], [19, 61, 4], [20, 89, 6]],
                "The ordinary member contains its complete three-row input");
        const applied = Probe.rows(beam.experiment.excludedRegions);
        compare(applied.length, 1, "The measured D20 member gets one exclusion");
        compare([applied[0].start, applied[0].end], [proposal.start, proposal.end],
                "The displayed proposal is applied to the measured file that supplied it");
        compare(Probe.rows(ordinary.experiment.excludedRegions).length, 0, "The ordinary member gets no beam region");
        verify(optionPanel() === undefined, "The second file does not prompt again");
        project.undo();
        compare(snapshotOf(project), before, "One Undo restores the whole pre-batch project selection");
        verifyBeamInterval(applied[0]);
    }

    function check_apply_options_data() {
        return ["defaults", "scale", "background", "excluded regions"].map(tag => ({tag: tag}));
    }

    function check_apply_options(data) {
        const project = restoreD20();
        const before = snapshotOf(project);
        const priorScale = project.currentExperiment.scale.value;
        compare(priorScale, 0.03125, "The D20 setup carries a distinctive fixed phase scale");
        loadD20(project);
        const panel = options();
        if (data.tag !== "defaults")
            click(stepControl(panel, data.tag === "excluded regions" ? "regions" : data.tag));
        answer(panel, "OK");
        tryCompare(settled, "count", 1, 5000, "One load settles after the combined options transaction");
        const experiment = project.currentExperiment;
        const observed = measured(experiment);
        verify(observed.length > 1000, "OK installs the observed D20 pattern even with an option unchecked");
        compare(observed[0], [0.0953, 4085.802, 27.899], "The first observation retains its raw angle, count and uncertainty");
        const regions = Probe.rows(experiment.excludedRegions);
        if (data.tag === "excluded regions")
            compare(regions.length, 0, "Unchecking exclusion keeps the original empty interval table");
        else {
            directBeamRegion(experiment);
        }
        if (data.tag === "background") {
            compare(parameters(experiment).background, before.roles.background,
                    "Unchecking background preserves the entire point table");
            compare(experiment.backgroundEstimateMode, before.roles.backgroundEstimateMode,
                    "Unchecking background preserves the prior estimate mode");
        } else {
            compare(experiment.backgroundEstimateMode, "auto", "Automatic background selects the saved Auto mode");
            verify(Probe.rows(experiment.background).length >= 2, "Automatic background places a fitted envelope");
        }
        if (data.tag === "scale")
            compare(experiment.scale.value, priorScale, "Unchecking scale preserves the entered phase scale");
        else
            verify(Number.isFinite(experiment.scale.value) && experiment.scale.value > 0 && experiment.scale.value !== priorScale,
                   "The peak-height control applies a finite non-identity factor to the linked phase");
        project.undo();
        const restored = snapshotOf(project);
        compare(restored.input, before.input, "One Undo restores the previous persisted experiment inputs");
        compare(restored.roles, before.roles, "One Undo restores scales, background and excluded regions");
        compare(restored.measured, before.measured, "One Undo restores the prior measured pattern");
        compare(restored.undo, before.undo, "One Undo returns to the preceding history boundary");
    }

    function check_wavelength_data() {
        return ["missing", "experiment", "file"].map(tag => ({tag: tag}));
    }

    function check_wavelength(data) {
        resetProject(false);
        const project = Session.project;
        verify(project.createExperiment(), "The measured data has an explicitly created target");
        if (data.tag === "file")
            verify(project.setExperimentType(project.currentExperimentIndex, "sampleForm", "single crystal"),
                   "A FullProf reflection file loads into a single-crystal target");
        openPage();
        if (data.tag === "experiment") {
            showInstrument = true;
            const field = pageControl("instrument.setup_wavelength");
            verify(field !== null && field.enabled,
                   "The instrument page exposes the wavelength value box");
            app.requestActivate();
            click(field);
            field.forceActiveFocus();
            tryVerify(() => {
                settle();
                return field.activeFocus;
            }, 2000, "The wavelength box receives the typed input");
            verify(SettingsProof.type(field, "1.0") && SettingsProof.key(field, Qt.Key_Return),
                   "Entering one Å explicitly submits the same numerical value as the placeholder");
        }
        const file = data.tag === "file" ? Qt.resolvedUrl(
            "../../fixtures/single_crystal/fullprof/sc-neut-cwl_tbti_basic/tbti.int") : inputs().second;
        verify(project.loadDataInto(project.currentExperiment, file), "The measured file reaches the options review");
        const panel = options();
        const asksWavelength = labels(panel).some(text => /^Wavelength(?:\s*[:(Å]|$)/i.test(text));
        compare(asksWavelength, data.tag === "missing",
                "The options ask for wavelength only when the file and existing setup cannot supply it");
        answer(panel, "Cancel");
    }

    function labels(panel) {
        return controls(panel.contentItem, "text")
            .filter(item => typeof item.text === "string" && item.visible)
            .map(item => item.text.trim());
    }

    function check_essential_fields_data() {
        return [
            {tag: "powder-xray", probe: "xray", field: /^(?:wavelength|anode)\b/i},
            {tag: "powder-tof", tof: true, field: /\bDIFC\b|D.?to.?TOF.*linear|linear.*calibration/i},
            {tag: "crystal-cwl", crystal: true, field: /^wavelength\b/i},
            {tag: "crystal-tof", crystal: true, tof: true}
        ];
    }

    function check_essential_fields(data) {
        resetProject(false);
        const project = Session.project;
        verify(project.createExperiment(), "The registry case starts from the common explicit Create action");
        const index = project.currentExperimentIndex;
        if (data.crystal)
            verify(project.setExperimentType(index, "sampleForm", "single crystal"),
                   "The registry admits the requested single-crystal form");
        if (data.tof)
            verify(project.setExperimentType(index, "beamMode", "time-of-flight"),
                   "The registry admits the requested time-of-flight mode");
        if (data.probe)
            verify(project.setExperimentType(index, "radiationProbe", data.probe),
                   "The registry admits the requested radiation probe");
        const rows = data.tof ? "1 1 0 41 2 0.85\n2 1 0 73 4 1.15\n3 2 0 290 9 1.4\n"
                              : "1 1 0 41 2\n2 1 0 73 4\n3 2 0 290 9\n";
        verify(SettingsProof.write(mailbox, "reflections.hkl", rows),
               "The reflection fixture carries its own non-default values");
        const file = data.crystal ? Qt.resolvedUrl(mailbox + "/reflections.hkl") : inputs().second;
        openPage();
        verify(project.loadDataInto(project.currentExperiment, file),
               "The registered type accepts its own measured file format");
        const panel = options();
        const fields = labels(panel);
        if (data.field)
            verify(fields.some(text => data.field.test(text)), "The type asks for its own essential value");
        if (data.tof && data.crystal)
            verify(!fields.some(text => /^wavelength\b|\bDIFC\b/i.test(text)),
                   "Single-crystal TOF uses the file's per-reflection wavelengths without powder calibration");
        answer(panel, "Cancel");
    }

    function check_skip_options_data() {
        return ["file", "web", "batch", "replace"].map(tag => ({tag: tag}));
    }

    function check_skip_options(data) {
        const replacing = data.tag === "replace";
        const project = restoreD20(replacing ? "all" : "fresh");
        const before = snapshotOf(project);
        try {
            if (data.tag === "file")
                disableQuestionsInPreferences();
            else
                Preferences.askDataLoadOptions = false;
            tryCompare(project, "askDataLoadOptions", false, 3000,
                       "The production setting disables optional questions on the project");
            if (replacing)
                loadD20(project);
            else
                openMeasured(project, data.tag);
            tryCompare(settled, "count", 1, 5000, "A calibrated load applies defaults with the switch off");
            compare(optionPanel(), undefined, "The opt-out suppresses the optional prompt");
            if (replacing) {
                waitForD20(project);
                const loaded = project.currentExperiment;
                directBeamRegion(loaded);
                compare(loaded.backgroundEstimateMode, "auto",
                        "The silent reload computes background for the new observations");
                const background = parameters(loaded).background;
                verify(background.length >= 2 && JSON.stringify(background) !== JSON.stringify(before.roles.background),
                       "The silent reload computes a new background envelope");
                verify(Number.isFinite(loaded.scale.value) && loaded.scale.value > 0 &&
                       loaded.scale.value !== before.roles.scale.value,
                       "The silent reload recomputes the earlier scale");
                project.undo();
                compare(snapshotOf(project), before, "One Undo restores the previous measured data and values");
                return;
            }
            if (data.tag === "batch") {
                compare(project.experiments.count, before.count + 2,
                        "The silent batch adds both requested separate experiments");
                const loaded = Probe.rows(project.experiments).map(row => row.experiment);
                verify(loaded.some(experiment => !experiment.calculationOnly &&
                       measured(experiment).length > 1000 && experiment.backgroundEstimateMode === "auto"),
                       "The silent batch applies automatic background to its D20 pattern");
                return;
            }
            const experiment = project.currentExperiment;
            verify(!experiment.calculationOnly, "A silent single-file load installs the measurements");
            compare(experiment.backgroundEstimateMode, "auto",
                    "The silent path enables or retains automatic background");
            if (data.tag !== "file")
                return;
            compare(Probe.rows(experiment.excludedRegions).length, 1,
                    "The silent path still applies the D20 low-angle exclusion");
            resetProject(false);
            const missing = Session.project;
            verify(missing.createExperiment(), "The missing-value control has a fresh experiment");
            verify(missing.loadDataInto(missing.currentExperiment, inputs().second),
                   "An uncalibrated CW load reaches the value check with the switch off");
            const required = options();
            verify(labels(required).some(text => /^Wavelength\b/i.test(text)),
                   "Turning off the optional popup still asks for missing wavelength");
            answer(required, "Cancel");
        } finally {
            const panel = optionPanel();
            if (panel)
                panel.reject();
            Preferences.askDataLoadOptions = true;
            Preferences.dialogShown = false;
        }
    }

    function disableQuestionsInPreferences() {
        Preferences.dialogTab = "projects";
        Preferences.dialogShown = true;
        const preferences = findChild(app, "preferences");
        tryVerify(() => {
            settle();
            return preferences.opened;
        }, 3000, "The production Preferences dialog opens on Projects");
        const choice = findChild(preferences, "preferences.askDataLoadOptions");
        verify(choice !== null, "The Projects tab exposes its measured-data loading preference");
        compare(choice.currentText, "Ask about the options", "The preference starts on the prompt option");
        const index = choice.find("Apply the defaults");
        verify(index >= 0, "The production preference contains the labelled default choice");
        app.requestActivate();
        click(choice);
        const list = choice.popup.contentItem;
        let option;
        tryVerify(() => {
            settle();
            option = list.itemAtIndex(index);
            return choice.popup.opened && option && Ui.exposed(option);
        }, 3000, "The preference renders the requested choice in its popup");
        app.update();
        verify(waitForRendering(option), "The requested preference option renders before the click");
        click(option);
        tryVerify(() => {
            settle();
            return choice.currentIndex === index && !choice.popup.visible;
        }, 3000, "Selecting the visible preference applies its labelled choice");
        click(preferences.standardButton(Dialog.Ok));
        tryCompare(preferences, "opened", false, 3000,
                   "Preferences closes before loading the known-wavelength dataset");
    }

    function cleanup() {
        showInstrument = false;
        Preferences.askDataLoadOptions = true;
        Preferences.dialogShown = false;
        const panel = optionPanel();
        if (panel)
            panel.reject();
        const page = pageItem();
        const menu = page && findChild(page, "experiments.load.dataMenu");
        if (menu && menu.visible)
            menu.close();
        for (const chooser of Probe.objectsWithProperty(app, "selectedFile"))
            if (chooser.visible && /measured data/i.test(chooser.title))
                chooser.reject();
        settled.target = null;
        Session.closeProject();
        cleanupOnlineControls();
    }
}
