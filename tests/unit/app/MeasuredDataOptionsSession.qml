// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

ExperimentWorkflowSession {
    SignalSpy { id: settled; signalName: "dataLoadSettled" }

    function inputs() {
        const fixture = SettingsProof.fileObservation(mailbox, "inputs.json");
        verify(fixture.exists, "The measured load uses committed D20 observations");
        return JSON.parse(fixture.text);
    }

    function restoreD20() {
        Session.closeProject();
        verify(Session.openProject(inputs().project), "The D20 setup includes its known wavelength and linked structure");
        openPage({page: AppState.Page.Experiment, group: "experiments"});
        settled.target = typeof Session.project.dataLoadSettled === "function" ? Session.project : null;
        settled.clear();
        return Session.project;
    }

    function controls(item, propertyName) {
        return Probe.objectsWithProperty(item, propertyName).concat(Render.descendants(item));
    }

    function optionPanel() {
        return Probe.objectsWithProperty(app, "opened").find(item => item.opened && item.contentItem &&
            Render.descendants(item.contentItem).some(control =>
                control.text === "Automatic scale" && typeof control.checked === "boolean"));
    }

    function options() {
        tryVerify(() => optionPanel() !== undefined, 5000,
                  "A measured-data route opens the options after reading the selected inputs");
        return optionPanel();
    }

    function choice(panel, label) {
        const result = controls(panel.contentItem, "checked").find(
            item => item.text === label && typeof item.checked === "boolean");
        verify(result !== undefined, "The load options expose the checkbox " + label);
        return result;
    }

    function answer(panel, label) {
        const button = controls(panel, "text").find(
            item => item.text === label && typeof item.clicked === "function" && item.visible);
        verify(button !== undefined, "The measured-data options expose the " + label + " action");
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
            const path = replacing ? inputs().second : file;
            click(dataAction(project, "dataFile", replacing));
            let chooser;
            tryVerify(() => {
                chooser = Probe.objectsWithProperty(app, "selectedFile").find(
                    item => item.visible && /measured data/i.test(item.title));
                return chooser !== undefined;
            }, 3000, "The file or Replace action opens its measured-data chooser");
            chooser.reject();
            tryCompare(chooser, "visible", false, 3000, "The chooser closes before its input is set");
            chooser.currentFolder = inputs().directory;
            chooser.selectedFile = path;
            click(dataAction(project, "dataFile", replacing));
            tryCompare(chooser, "visible", true, 3000, "The real menu reopens the prepared chooser");
            compare(String(chooser.selectedFile), path, "The chooser carries the requested input file");
            chooser.accept();
            tryCompare(chooser, "visible", false, 3000, "The file selection closes before options");
        }
    }

    function seedReplacement(project) {
        openMeasured(project, "file");
        answer(options(), "OK");
        tryVerify(() => !project.currentExperiment.calculationOnly &&
                        measured(project.currentExperiment).length > 1000, 5000,
                  "Replacement starts with an existing measured D20 pattern");
        settled.clear();
    }

    function check_cancel_options_data() {
        return ["file", "web", "batch", "replace"].map(tag => ({tag: tag}));
    }

    function check_cancel_options(data) {
        const project = restoreD20();
        const original = snapshotOf(project);
        if (data.tag === "replace")
            seedReplacement(project);
        const before = snapshotOf(project);
        openMeasured(project, data.tag);
        const panel = options();
        compare(snapshotOf(project), before, "The pending options do not publish measured data or another edit");
        if (data.tag === "web")
            verify(!labels(panel).some(text => /^(?:radiation(?: probe)?|probe)\b/i.test(text)),
                   "The collection's explicit neutron metadata does not prompt for radiation");
        if (data.tag === "replace") {
            verify(!choice(panel, "Automatic excluded regions").checked,
                   "Replacement with an existing interval defaults to keeping that interval");
            verify(!choice(panel, "Automatic background").checked,
                   "Replacement with an existing background defaults to keeping that background");
            verify(choice(panel, "Automatic scale").checked, "Replacement still defaults to scaling");
        }
        answer(panel, "Cancel");
        compare(snapshotOf(project), before, "Cancel retains the selected experiment, measurements and Undo history");
        if (data.tag === "replace") {
            project.undo();
            compare(snapshotOf(project), original, "The first Undo removes the original load after cancelled Replace");
        }
    }

    function check_apply_batch() {
        const project = restoreD20();
        const before = snapshotOf(project);
        openMeasured(project, "batch");
        const panel = options();
        compare(project.experiments.count, before.count, "The pending batch publishes no experiment");
        answer(panel, "OK");
        tryCompare(settled, "count", 1, 5000, "The two inputs settle as one batch");
        compare(project.experiments.count, before.count + 2,
                "One confirmation adds both separate experiments and keeps the selected setup");
        verify(optionPanel() === undefined, "The second file does not prompt again");
        project.undo();
        compare(snapshotOf(project), before, "One Undo restores the whole pre-batch project selection");
    }

    function check_apply_options_data() {
        return ["defaults", "scale", "background", "excluded regions"].map(tag => ({tag: tag}));
    }

    function check_apply_options(data) {
        const project = restoreD20();
        const before = snapshotOf(project);
        const priorScale = project.currentExperiment.scale.value;
        compare(priorScale, 0.03125, "The D20 setup carries a distinctive fixed phase scale");
        openMeasured(project, "file");
        const panel = options();
        for (const [key, label] of [["excluded regions", "Automatic excluded regions"],
                                   ["background", "Automatic background"], ["scale", "Automatic scale"]]) {
            const box = choice(panel, label);
            verify(box.checked, "A fresh D20 experiment defaults to " + label);
            if (data.tag === key)
                click(box);
        }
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
            compare(regions.length, 1, "The D20 pattern receives one ordinary excluded region");
            verify(regions[0].start <= 0.0953 && regions[0].end >= 4.8953 && regions[0].end <= 6.996,
                   "The D20 interval covers the observed beam and its rising shoulder");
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
        if (data.tag === "experiment")
            project.currentExperiment.instrument.parameterNamed("setup_wavelength").value = 1.79;
        openPage({page: AppState.Page.Experiment, group: "experiments"});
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
        openPage({page: AppState.Page.Experiment, group: "experiments"});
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
        const project = restoreD20();
        if (data.tag === "replace")
            seedReplacement(project);
        const before = snapshotOf(project);
        const preferencesButton = Ui.find(Ui.windowRoot(app), "appBar.button.preferences");
        verify(preferencesButton !== null, "The production app exposes the Preferences button");
        click(preferencesButton);
        const preferences = findChild(app, "preferences");
        verify(preferences !== null, "Preferences provides the measured-load popup setting");
        const projects = findChild(preferences, "preferences.tab.projects");
        verify(projects !== null, "Preferences exposes the Projects settings tab");
        click(projects);
        const toggle = controls(preferences, "checked").find(item => item.visible &&
            typeof item.checked === "boolean" && typeof item.text === "string" &&
            /(?:show|ask).*(?:load|measured data)|(?:load|measured data).*(?:options|popup)/i.test(item.text));
        verify(toggle !== undefined && toggle.checked, "The measured-data options setting defaults to on");
        click(toggle);
        preferences.close();
        tryCompare(preferences, "visible", false, 3000, "Preferences closes before loading the known-wavelength dataset");
        try {
            openMeasured(project, data.tag);
            tryCompare(settled, "count", 1, 5000, "A known-wavelength load silently applies defaults with the switch off");
            compare(optionPanel(), undefined, "The opt-out suppresses the optional prompt");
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
            if (data.tag === "replace") {
                compare(measured(experiment), [[18, 51, 3], [19, 61, 4], [20, 89, 6]],
                        "The silent Replace path installs the new file");
                compare(parameters(experiment).excludedRegions, before.roles.excludedRegions,
                        "Silent Replace defaults to retaining the existing excluded region");
            }
            if (data.tag !== "file")
                return;
            compare(Probe.rows(experiment.excludedRegions).length, 1,
                    "The silent path still applies the D20 low-angle exclusion");
            verify(experiment.scale.value !== 0.03125, "The silent path still applies phase scaling");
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
            click(preferencesButton);
            click(projects);
            if (!toggle.checked)
                click(toggle);
            preferences.close();
        }
    }

    function cleanup() {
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
        cleanupOnlineControls();
    }
}
