import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import "UiInteraction.js" as Ui
import QtTest
import ReportAcceptance 1.0
import edi.app
import EdiAcceptance 1.0
import EdiSymmetryReference 1.0
import "SignalContract.js" as SignalContract
import "ExperimentText.js" as ExperimentText
import "../../fixtures/e04_t1/oracle.js" as Oracle

TestCase {
    id: test
    name: "E04T1Acceptance"
    when: windowShown
    property var appWindow
    // A JS field records evaluations without creating a QML NOTIFY dependency
    // on the counter itself (which would manufacture a binding loop).
    property var unrelatedEvaluations: ({
            count: 0
        })
    property var unrelatedParameter: null
    property real unrelatedValue: {
        if (!unrelatedParameter)
            return 0;
        unrelatedEvaluations.count++;
        return unrelatedParameter.value;
    }
    Component {
        id: application
        Main {}
    }

    function initTestCase() {
        failOnWarning(/.*/);
        appWindow = application.createObject(null);
        verify(appWindow !== null, "gate 2: production Main loads under the actual registered module");
    }
    function init() {
        // A partial run can encounter Qt Graphs' first probe in any case.
        // Exempt its exact context/first-window diagnostics only on a software offscreen
        // host whose independent QOpenGLContext creation actually fails.
        failOnWarning(Probe.softwareOffscreenWithoutGl() ? /\A(?!(?:QRhiGles2: Failed to create (?:temporary context|context)|window doesn\x27t exist\.)\z)[\s\S]*\z/ : /.*/);
        Probe.clearWatches();
        unrelatedParameter = null;
        // A refusal the last test asked for may still be open, over the page.
        Probe.visibleDialogs(appWindow).forEach(dialog => dialog.close());
        tryVerify(() => Probe.visibleDialogs(appWindow).length === 0, 3000, "The last test's dialogs are closed");
        Session.closeProject();
    }
    function cleanupTestCase() {
        Probe.clearWatches();
        Session.closeProject();
        verify(waitForRendering(appWindow.contentItem), "I10: pending page loads settle before the test window is destroyed");
        appWindow.destroy();
    }
    function open(path) {
        const url = path.startsWith("tests/fixtures/") ? Qt.resolvedUrl("../../fixtures/" + path.slice("tests/fixtures/".length)) : Probe.repoUrl(path);
        Session.openProject(path.startsWith(ExampleRoots.fixed("")) ? SettingsProof.copyProject(url) : url);
        verify(Session.hasProject, "gate 3: committed project loads: " + path + " " + Session.lastError);
        return Session.project;
    }
    function example(index) {
        const project = open(ExampleRoots.fixed("") + Oracle.frozen.examples[index].id + "/project");
        tryVerify(() => Probe.computedCurrent(project.currentExperiment), 10000, "I9: the committed example completes its initial calculation");
        return project;
    }
    function rows(model) {
        return Probe.rows(model);
    }
    function fieldNames(model) {
        return rows(model).map(r => r.parameter.name);
    }
    function visibleControl(name) {
        return Ui.control(Probe, appWindow, name);
    }
    function click(name) {
        Ui.click(test, Probe, appWindow, name);
    }

    function ordered(actual, expected, requirement) {
        compare(JSON.stringify(actual), JSON.stringify(expected), requirement);
    }
    function tokens(model) {
        return rows(model).map(r => r.token);
    }
    // A value and what is written from it: the file's spelling of it, in a field too, and the slider's step.
    readonly property var valueSignals: ["fileEditValueChanged", "fileSavedValueChanged", "fileValueChanged", "sliderStepChanged", "valueChanged"]
    function onlyEvents(handle, names, requirement) {
        const events = Probe.events(handle);
        compare(SignalContract.violation(events, names), "", requirement);
        return events;
    }
    function findParameter(project, path) {
        const matches = rows(project.parameters).filter(r => r.path === path);
        compare(matches.length, 1, "I4: each canonical parameter path resolves exactly once: " + path);
        return matches[0].parameter;
    }
    function categories(model, expected) {
        const actual = rows(model);
        ordered(actual.map(r => [r.categoryId, r.tier]), expected, "I7: category identities, presentation tiers and order equal frozen declarations");
        compare(new Set(actual.map(r => r.categoryId)).size, actual.length, "I7: every present category occurs exactly once");
        return actual;
    }
    // The numerical inputs of one example, from its files' declared fields.
    function analysisPaths(example, corpus) {
        const paths = ["length_a", "length_b", "length_c", "angle_alpha", "angle_beta", "angle_gamma"].map(name => "structure.cell." + name);
        example.structureLoops.atom_site.forEach(atom => ["fract_x", "fract_y", "fract_z", "occupancy", "adp_iso"].forEach(name => paths.push("structure.atom_sites[" + atom.id + "]." + name)));
        corpus.instrumentFields.forEach(name => paths.push("experiment.instrument." + name));
        corpus.peakFields.forEach(name => paths.push("experiment.instrument_profile." + name));
        paths.push("experiment.peak_profile.cutoff_widths", "experiment.linked_structures[" + example.structure + "].scale");
        for (let point = 1; point <= example.background; ++point)
            paths.push("experiment.background[" + point + "].position", "experiment.background[" + point + "].intensity");
        if (corpus.scalars["_absorption.mu_r"] !== undefined)
            paths.push("experiment.absorption.mu_r");
        if (example.texture > 0)
            ["march_r", "march_random_fract", "index_h", "index_k", "index_l"].forEach(name => paths.push("experiment.preferred_orientation[" + example.structure + "]." + name));
        return paths;
    }
    function test_loaded_category_models_and_type_change() {
        // CW -> TOF -> CW in ONE session, deliberately without closing between opens.
        for (let i = 0; i < Oracle.frozen.examples.length; ++i) {
            const expected = Oracle.frozen.examples[i];
            const project = example(i);
            const structure = project.currentStructure;
            const experiment = project.currentExperiment;
            categories(structure.categories, [["space_group", "Basic"], ["cell", "Basic"], ["atom_site", "Basic"], ["atom_site_aniso", "Basic"], ["scattering_length", "Extras"], ["geom", "Extras"], ["space_group_symop", "Info"], ["expanded_atom_site", "Info"], ["geom_bond", "Info"]]);
            // In the order the page shows them; the pattern and the reflections are on the Info tab (ADR-0118).
            const expCategories = [["instrument", "Basic"], ["excluded_region", "Basic"], ["background", "Basic"], ["background_estimate", "Extras"], ["linked_structure", "Basic"], ["peak_profile", "Basic"], ["absorption", "Extras"]];
            // A preferred orientation belongs to constant wavelength here.
            if (i !== 1)
                expCategories.push(["preferred_orientation", "Extras"]);
            expCategories.push(["scattering_source", "Extras"], ["data", "Info"], ["refln", "Info"]);
            const actual = categories(experiment.categories, expCategories);
            const counts = {
                background: expected.background,
                excluded_region: expected.excluded,
                linked_structure: 1,
                preferred_orientation: expected.texture
            };
            Object.keys(counts).forEach(key => {
                if (counts[key] !== undefined)
                    compare(actual.find(r => r.categoryId === key).itemCount, counts[key], "I7: category row counts come from committed project loops: " + key);
            });
            categories(project.analysis.categories, [["minimizer", "Extras"], ["fitting_mode", "Extras"], ["alias", "Extras"], ["constraint", "Extras"]]);
            // ADR-0053: Analysis lists every numerical input, and says of each whether a fit can free it.
            const corpus = Oracle.frozen.corpus.find(entry => entry.project.split("/").slice(-2)[0] === expected.id);
            const listed = rows(project.parameters);
            ordered(listed.map(row => row.path).sort(), analysisPaths(expected, corpus).sort(), "I15: Analysis lists exactly the project's numerical inputs: " + expected.id);
            // Those symmetry sets are supplied independently by crysta.
            const reference = SymmetryOracle.structures(corpus.project).find(block => block.name === expected.structure);
            verify(reference !== undefined, "The independent oracle supplies the fixture's selected structure: " + expected.structure);
            const dependent = reference.rows.filter(row => !row.independent);
            verify(dependent.length > 0, "I15/: independent reference supplies symmetry-dependent fields");
            dependent.forEach(field => {
                const path = field.category === "cell" ? "structure.cell." + field.name : "structure.atom_sites[" + field.row + "]." + field.name;
                verify(!listed.find(row => row.path === path).fittable, "I15: a value symmetry sets cannot be fitted: " + path);
            });
            const inputs = rows(project.parameters).filter(row => /position$|cutoff_widths$|index_[hkl]$/.test(row.path));
            verify(inputs.length > 0 && inputs.every(row => !row.fittable), "I15: a value that is no parameter cannot be fitted");
            // In the first example Ba's displacement follows La's by a constraint.
            const constrained = i === 0 ? 1 : 0;
            const dependentFree = dependent.filter(row => row.category === "cell" ? expected.structureScalars["_cell." + row.name].free : expected.structureLoops.atom_site.find(atom => atom.id === row.row)[row.name].free).length;
            compare(project.parameters.freeCount, expected.free - dependentFree - constrained, "I7/: bracket-derived free count excludes dependent fields");
            compare(project.parameters.fixedCount, listed.filter(row => row.fittable && !row.parameter.free).length, "I7/: the fixed count is of the values a fit could free");
            const atoms = rows(structure.atomSites);
            compare(atoms.length, expected.atoms, "I7: all committed atoms are shown");
            const atomFields = {
                fractX: "fract_x",
                fractY: "fract_y",
                fractZ: "fract_z",
                occupancy: "occupancy",
                adpIso: "adp_iso"
            };
            atoms.forEach((atom, index) => {
                const frozen = expected.structureLoops.atom_site[index];
                compare(atom.label, frozen.id, "I7: atom order and label match the committed loop");
                compare(atom.typeSymbol, frozen.type_symbol, "I7: atom species matches the committed loop");
                compare(atom.wyckoffLetter, frozen.wyckoff_letter, "I7: Wyckoff letter matches the committed loop");
                compare(atom.adpType, frozen.adp_type, "I7: displacement type matches the committed loop");
                Object.keys(atomFields).forEach(role => {
                    const value = frozen[atomFields[role]];
                    compare(atom[role].value, value.value, "I7: every atom parameter retains its committed value");
                    compare(atom[role].free, value.free, "I7: every atom parameter retains its free flag");
                });
            });
            const cellFields = {
                lengthA: "length_a",
                lengthB: "length_b",
                lengthC: "length_c",
                angleAlpha: "angle_alpha",
                angleBeta: "angle_beta",
                angleGamma: "angle_gamma"
            };
            Object.keys(cellFields).forEach(role => {
                const frozen = expected.structureScalars["_cell." + cellFields[role]];
                compare(structure.cell[role].value, frozen.value, "I7: all cell fields equal committed values");
                compare(structure.cell[role].free, frozen.free, "I7: all cell fields retain free flags");
            });
            compare(project.name, expected.projectScalars["_metadata.name"], "I7: Project Description uses loaded metadata");
            compare(structure.spaceGroup.nameHM, expected.spaceGroup, "I7: loaded space-group spelling");
            compare(structure.spaceGroup.coordSystemCode, expected.code, "I7: loaded setting code");
            compare(structure.spaceGroup.crystalSystem, expected.system, "I7: International Tables crystal system");
            ["minimum", "maximum", "step", "points"].forEach((name, j) => fuzzyCompare(experiment.measuredRange[name], expected.range[j], 1e-12, "seam 9: nominal range and nonuniform D20 axis: " + name));
        }
    }
    function test_all_committed_profiles_and_current_experiment() {
        let opened = "";
        Oracle.frozen.corpus.forEach(expected => {
            const project = opened === expected.project ? Session.project : open(expected.project);
            opened = expected.project;
            const index = recordedIndex(project, expected);
            verify(index >= 0, "I7: frozen experiment exists in the project: " + expected.project + " " + expected.experiment);
            project.currentExperimentIndex = index;
            selectRecordedBank(project, expected);
            const experiment = project.currentExperiment;
            compare(experiment.name, expected.experiment, "I7: current-experiment selection changes the rendered object");
            if (expected.singleCrystal) {
                compare(rows(experiment.peak).length, 0, "I15: a single crystal exposes no powder profile slots");
                const reflections = rows(experiment.singleCrystalReflections).length;
                if (expected.loops.refln)
                    compare(reflections, expected.loops.refln.length, "I7: the single-crystal category retains every authored reflection");
                else
                    verify(reflections > 0, "I7: a project without a measurement lists its calculated reflections");
                ordered(fieldNames(experiment.extinction).sort(), expected.extinctionFields.slice().sort(), "I15: a single crystal exposes exactly the fields of its extinction type: " + expected.project);
                rows(experiment.extinction).forEach(row => {
                    const frozen = expected.scalars["_extinction." + row.parameter.name];
                    verify(frozen !== undefined, "I7: every extinction field has an independent input declaration");
                    compare(row.parameter.value, frozen.value, "I7: extinction values equal committed single-crystal inputs");
                    compare(row.parameter.free, frozen.free, "I7: extinction free flags equal committed brackets");
                });
                return;
            }
            compare(experiment.peakType, expected.peakType, "I7: the selector shows the loaded profile");
            ordered(fieldNames(experiment.instrument), expected.instrumentFields, "I15: mode-specific instrument fields: " + expected.project + " " + expected.experiment);
            const peakRows = rows(experiment.peak).concat(rows(experiment.peakAsymmetry), rows(experiment.peakOther).filter(r => r.parameter.name.startsWith("mixing_eta_")));
            const wanted = expected.peakFields.concat(expected.unusedFreeFields);
            ordered(peakRows.map(r => r.parameter.name).sort(), wanted.slice().sort(), "I15: no inert storage fields, no hidden free parameters: " + expected.project);
            peakRows.forEach(row => {
                const frozen = expected.scalars["_peak." + row.parameter.name] || expected.peakDefaults[row.parameter.name];
                verify(frozen !== undefined, "Every displayed peak field has a saved input or declared neutral default: " + expected.project + " " + expected.experiment + " " + row.parameter.name);
                compare(row.parameter.value, frozen.value, "I7: displayed value equals project text");
                compare(row.parameter.free, frozen.free, "I7: displayed free flag equals bracket rule");
                compare(row.usedByProfile, !expected.unusedFreeFields.includes(row.parameter.name), "I15: unused free storage is explicitly marked");
            });
            rows(experiment.instrument).forEach(row => {
                const frozen = expected.scalars["_instrument." + row.parameter.name];
                compare(row.parameter.value, frozen.value, "I7: every instrument value equals the committed input");
            });
            if (expected.scalars["_background_estimate.mode"] === "auto") {
                // Estimated again from the pattern when the project opens (ADR-0040), so not the saved points.
                verify(rows(experiment.background).length > 1, "I7: an automatic background is shown: " + expected.project);
            } else if (expected.loops.background !== undefined) {
                const frozenBackground = expected.loops.background;
                const polynomial = frozenBackground[0].coef !== undefined;  // or Chebyshev: terms, not points
                const background = rows(polynomial ? experiment.backgroundTerms : experiment.background);
                compare(background.length, frozenBackground.length, "I7: complete background loop is shown: " + expected.project);
                background.forEach((row, index) => {
                    if (polynomial) {
                        compare(row.order, frozenBackground[index].order.value, "I7: background term order is unchanged");
                        compare(row.coef.value, frozenBackground[index].coef.value, "I7: background coefficient is unchanged");
                        compare(row.coef.free, frozenBackground[index].coef.free, "I7: background coefficient's free flag is unchanged");
                        return;
                    }
                    compare(row.position, frozenBackground[index].position.value, "I7: background abscissa is unchanged");
                    compare(row.intensity.value, frozenBackground[index].intensity.value, "I7: background ordinate is unchanged");
                    compare(row.intensity.free, frozenBackground[index].intensity.free, "I7: background free flag is unchanged");
                });
            }
            const prefix = expected.mode === "cwl" ? "cwl_" : "tof_";
            ordered(tokens(experiment.peakTypeOptions).sort(), Object.keys(Oracle.frozen.profiles).filter(p => p.startsWith(prefix)).sort(), "I17: exactly independently declared profiles for this loaded experiment type");
            ordered(tokens(experiment.backgroundTypeOptions), ["line-segment", "chebyshev", "polynomial"], "The background selector offers exactly the independently declared computable families");
            ordered(tokens(project.analysis.minimizerTypeOptions), ["crysta"], "I17: minimizer selector offers exactly the supported engine");
            const declaration = Oracle.frozen.projects.find(p => p.path === expected.project);
            const scanDeclared = declaration !== undefined && declaration.analysis["_sequential_fit.data_dir"] !== undefined;
            const modes = scanDeclared ? ["independent", "joint", "sequential", "single"] : project.experiments.count > 1 ? ["independent", "joint", "single"] : ["single"];
            ordered(tokens(project.analysis.fittingModeOptions).sort(), modes, "The selector offers only the modes applicable to the committed experiment and scan input: " + expected.project);
            ordered(tokens(experiment.absorptionTypeOptions).sort(), (expected.mode === "cwl" ? ["none", "cylinder-hewat", "cylinder-lobanov"] : ["none", "cylinder"]).sort(), "I17: exactly the beam-scoped absorption families");
            compare(experiment.beamModeToken, expected.mode === "cwl" ? "constant wavelength" : "time-of-flight", "seam 7: spaced token and effective undeclared beam mode");
        });
    }
    function test_parameter_identity_uncertainty_ranges_and_units() {
        let project = example(0);
        const cell = project.currentStructure.cell;
        compare(cell.lengthA, findParameter(project, "structure.cell.length_a"), "I4: sidebar and Analysis share identity");
        compare(cell.lengthA.value, 3.88, "seam 1: no length conversion");
        compare(cell.lengthA.displayUnits, "Å", "seam 1: Angstrom presentation");
        compare(cell.angleGamma.value, 90, "seam 11: no radians cross the boundary");
        compare(cell.angleGamma.displayUnits, "deg", "seam 11: degree presentation");
        verify(!cell.lengthA.hasUncertainty, "seam 2: empty parentheses mean absent uncertainty");
        verify(!cell.lengthB.hasUncertainty, "seam 2: a bare number has no uncertainty");
        const la = rows(project.currentStructure.atomSites)[0];
        compare(la.occupancy.minimum, 0, "seam 4: bounded occupancy lower endpoint");
        compare(la.occupancy.maximum, 1, "seam 4: bounded occupancy upper endpoint");
        compare(project.currentExperiment.scale.minimum, -Infinity, "seam 4: scale has no lower bound");
        compare(project.currentExperiment.scale.maximum, Infinity, "seam 4: scale has no upper bound");
        const absorption = rows(project.currentExperiment.absorption)[0].parameter;
        compare(absorption.minimum, 0, "seam 4: absorption is half bounded");
        compare(absorption.maximum, Infinity, "seam 4: absorption has no upper bound");
        project = example(1);
        compare(findParameter(project, "experiment.instrument.calib_d_to_tof_linear").value, 7476.91, "seam 1: TOF calibration retains stored units");
        // The starting values above have no uncertainties; these come from a fit: 8.4953(3).
        const fitted = open(ExampleRoots.fixed("pd-xray-cwl_latp_scan-4f/project"));
        const structures = rows(fitted.structures).map(row => row.name);
        verify(structures.includes("latp"), "seam 2: the project with fitted uncertainties holds its structure");
        fitted.currentStructureIndex = structures.indexOf("latp");
        compare(fitted.currentStructure.cell.lengthA.value, 8.4953, "seam 2: the value before the parentheses");
        verify(fitted.currentStructure.cell.lengthA.hasUncertainty, "seam 2: digits in parentheses are an uncertainty");
        fuzzyCompare(fitted.currentStructure.cell.lengthA.uncertainty, 0.0003, 1e-15, "seam 2: decimal uncertainty expansion");
    }
    function test_invalid_write_is_silent_and_state_preserving() {
        const project = example(0);
        const occupancy = rows(project.currentStructure.atomSites)[0].occupancy;
        const handle = Probe.watch(occupancy);
        occupancy.value = 1.5;
        compare(occupancy.value, 0.5, "I6: refused write preserves state");
        compare(occupancy.lastError, "Occupancy must lie between 0 and 1", "I6: the refusal names the value and its range");
        const events = Probe.events(handle);
        verify(events.valueChanged === undefined, "I6: refused write emits no value change");
        Object.keys(events).forEach(name => compare(name, "lastErrorChanged", "I6: no state signal after refusal"));
    }
    function test_one_value_notifies_only_its_dependents() {
        const project = example(0);
        const parameterRows = rows(project.parameters);
        const targetRow = parameterRows.findIndex(r => r.path === "experiment.instrument_profile.broad_gauss_u");
        verify(targetRow >= 0, "I4: tested parameter exists");
        const target = parameterRows[targetRow].parameter;
        unrelatedParameter = project.currentStructure.cell.lengthA;
        const handles = parameterRows.map(r => Probe.watch(r.parameter));
        const tableWatch = Probe.watch(project.parameters);
        const projectWatch = Probe.watch(Session);
        const objectWatch = Probe.watch(project);
        const experimentWatch = Probe.watch(project.currentExperiment);
        const patternWatch = Probe.watch(project.currentExperiment.pattern);
        const before = unrelatedEvaluations.count;
        compare(project.modified, false, " saving: opening starts unmodified");
        target.value = 0.173;
        compare(target.value, 0.173, "I6: parameter write reaches the core");
        parameterRows.forEach((row, i) => onlyEvents(handles[i], i === targetRow ? valueSignals : [], "I3: a single value cannot refresh unrelated fields or objects: " + row.path));
        compare(unrelatedEvaluations.count, before, "I3: unrelated binding never re-evaluates");
        onlyEvents(projectWatch, [], "I5: a parameter write cannot replace Session.project");
        //  ADR-0017 §13: the first edit sets only the dependent dirty flag.
        compare(project.modified, true, " saving: a successful edit marks the project modified");
        // Undo offers the edit (ADR-0017), and the list of experiments by instrument is read again, once.
        onlyEvents(objectWatch, ["bankLabelsChanged", "calculatingChanged", "canUndoChanged", "currentBankChanged", "currentDatasetIndexChanged", "edited", "modifiedChanged", "projectEdited", "undoLabelChanged"], "I3/I9: an edit changes the dirty state, undo, the experiment list and the queued calculation, each once");
        compare((Probe.events(objectWatch).modifiedChanged || []).length, 1, "I3: first edit notifies the dirty flag exactly once");
        onlyEvents(experimentWatch, ["patternWentStale"], "I3/I9: edit publishes only the dependent pattern staleness signal");
        compare((Probe.events(experimentWatch).patternWentStale || []).length, 1, "I9: one edit stales the pattern exactly once");
        const events = onlyEvents(tableWatch, ["dataChanged", "synced"], "I3: one table update and one sync completion, no reset/layout change");
        compare(events.dataChanged[0].first, targetRow, "I3: changed row starts at edited parameter");
        compare(events.dataChanged[0].last, targetRow, "I3: no other row is invalidated");
        ordered(events.dataChanged[0].roles, [Probe.roleNumber(project.parameters, "value")], "I3: only the changed value role is invalidated");
        tryVerify(() => Probe.events(patternWatch).dataChanged !== undefined, 5000, "I3/I9: a coalesced edit publishes a recalculated pattern");
        const patternEvents = Probe.events(patternWatch);
        ordered(Object.keys(patternEvents).sort(), ["dataChanged", "staleChanged"], "I3/I9: recalculation changes only pattern values and currentness");
        compare(patternEvents.dataChanged.length, 1, "I3: one recalculation publishes values exactly once");
        compare(patternEvents.staleChanged.length, 2, "I9: one edit transitions current to stale and back to current");
        ordered(patternEvents.dataChanged[0].roles, ["intensityCalc", "dSpacing", "intensityBkg", "calcStatus", "residual", "componentIntensities", "outsideAxis"].map(name => Probe.roleNumber(project.currentExperiment.pattern, name)), "I3: recalculation invalidates the calculated columns and no measured one");
        Probe.clearWatches();
        const noOp = Probe.watch(target);
        const modifiedWatch = Probe.watch(project);
        target.value = 0.173;
        onlyEvents(noOp, [], "I3: assigning the same value emits nothing");
        onlyEvents(modifiedWatch, [], "I3/I9: an equal write is no edit: nothing is calculated and nothing notified");
        target.value = 0.174;
        onlyEvents(noOp, valueSignals, "I3: a later changed value still emits exactly once");
        onlyEvents(modifiedWatch, ["bankLabelsChanged", "calculatingChanged", "currentBankChanged", "currentDatasetIndexChanged", "edited", "projectEdited"], "I3/I9: a later edit may recalculate but cannot re-notify an already dirty flag");
    }
    function test_table_write_shares_parameter_identity() {
        const project = example(0);
        const table = rows(project.parameters);
        const row = table.findIndex(r => r.path === "experiment.instrument_profile.broad_gauss_u");
        const parameter = table[row].parameter;
        const handle = Probe.watch(parameter);
        verify(Probe.writeRole(project.parameters, row, "value", 0.247), "I6: Analysis table supports value edits");
        compare(parameter.value, 0.247, "I4: table edit reaches the same sidebar object");
        onlyEvents(handle, valueSignals, "I3: table write has the same narrow notification contract");
    }
    function test_profile_and_absorption_round_trip() {
        let project = example(0);
        let exp = project.currentExperiment;
        const originalText = exp.text.text;
        const originalProfile = exp.peakType;
        const before = rows(exp.peak).map(r => [r.parameter.name, r.parameter.value, r.parameter.free]);
        exp.peakType = "cwl_tch_pseudo_voigt_fcj";
        ordered(fieldNames(exp.peakAsymmetry), ["asym_fcj_sl", "asym_fcj_dl"], "I17: FCJ fields engage");
        rows(exp.peakAsymmetry).forEach(r => {
            compare(r.parameter.value, 0, "I17: new FCJ field uses loader default");
            verify(!r.parameter.free, "I17: new FCJ field starts fixed");
        });
        const fcjTags = ["_instrument_profile.asym_fcj_sl", "_instrument_profile.asym_fcj_dl"];
        fcjTags.forEach(tag => verify(exp.text.text.includes(tag + " "), "I17: the active FCJ field is persisted"));
        exp.peakType = originalProfile;
        ordered(rows(exp.peak).map(r => [r.parameter.name, r.parameter.value, r.parameter.free]), before, "I17: the TCH and FCJ round trip retains every shared value and free flag");
        tryVerify(() => exp.text.text.includes("_data.intensity_calc"), 5000, "I17: returning to TCH republishes its calculated writer text");
        compare(exp.text.text, originalText, "I17: the TCH and FCJ round trip restores Experiment Text byte for byte");
        exp.peakType = "cwl_pseudo_voigt_berar_baldinozzi";
        ordered(fieldNames(exp.peakAsymmetry), Oracle.frozen.profiles[exp.peakType].filter(name => name.startsWith("asym_")), "I17: BeBa replaces FCJ");
        compare(rows(exp.peakAsymmetry)[4].parameter.value, 180, "I17: BeBa limit loader default");
        fcjTags.forEach(tag => verify(!exp.text.text.includes(tag + " "), "I17: the disengaged FCJ field disappears from Text"));
        const mixingTags = ["_peak_profile.mixing_eta_0", "_peak_profile.mixing_eta_1"];
        mixingTags.forEach(tag => verify(exp.text.text.includes(tag + " "), "I17: the active BeBa mixing field is persisted"));
        // The constant-wavelength profile family reshapes each family to its owned slots.
        // BeBa shares Caglioti U/V/W; TCH X/Y are removed and newly defaulted.
        exp.peakType = originalProfile;
        ordered(rows(exp.peak).slice(0, 3).map(r => [r.parameter.name, r.parameter.value, r.parameter.free]), before.slice(0, 3), "I17 D-j: BeBa and TCH retain their shared Caglioti values and free flags");
        ordered(fieldNames(exp.peak), Oracle.frozen.profiles[originalProfile], "I17: returning to TCH restores exactly its own parameter slots");
        mixingTags.forEach(tag => verify(!exp.text.text.includes(tag + " "), "I17: returning to TCH removes the mixing field"));
        verify(!exp.text.text.includes("_data.intensity_calc"), "I17: the returned profile is stale until its queued recalculation publishes");
        tryVerify(() => exp.text.text.includes("_data.intensity_calc"), 5000, "I17: the queued recalculation republishes the computed experiment text");
        ["none", "cylinder-lobanov", "cylinder-hewat"].forEach(token => {
            exp.absorptionType = token;
            ordered(fieldNames(exp.absorption), token === "none" ? [] : ["mu_r"], "I17: absorption switches shown fields");
        });
        project.analysis.fittingMode = "joint";
        ordered(rows(project.analysis.jointWeights).map(r => [r.experiment, r.weight]), [["hrpt", 1]], "I17: joint mode exposes the current experiment's weight");
        project.analysis.fittingMode = "sequential";
        verify(rows(project.analysis.categories).some(r => r.categoryId === "sequential_fit"), "I17: scan declaration is shown");
        project.analysis.fittingMode = "single";
        categories(project.analysis.categories, [["minimizer", "Extras"], ["fitting_mode", "Extras"], ["alias", "Extras"], ["constraint", "Extras"]]);
        ordered(rows(project.analysis.jointWeights).map(r => [r.experiment, r.weight]), [["hrpt", 1]], "Inactive joint weights remain in the model while their category and scan categories are hidden");
        project = example(1);
        exp = project.currentExperiment;
        exp.peakType = "tof_jorgensen";
        const unused = rows(exp.peak).filter(r => !r.usedByProfile);
        ordered(unused.map(r => r.parameter.name), ["broad_lorentz_gamma_1"], "I15: free Lorentzian survives Jorgensen switch");
        exp.peakType = "tof_pseudo_voigt";
        ordered(rows(exp.peak).filter(r => !r.usedByProfile).map(r => r.parameter.name).sort(), ["decay_beta_0", "decay_beta_1"], "I15: free decay fields survive pseudo-Voigt switch");
        exp.absorptionType = "cylinder";
        ordered(fieldNames(exp.absorption), ["abscor1"], "I17: the TOF cylinder exposes exactly the live ABSCOR1 field");
    }
    function test_pattern_and_saved_text_through_independent_surface() {
        // Frozen separate-surface regression pins, not independent physics claims.
        const references = Probe.reference();
        compare(references.length, 3, "I8/I9: unchanged Python surface produced every reference");
        const linkedSha = Probe.linkedCrystaSha();
        compare(linkedSha.length, 40, "I8: the app build carries a full linked crysta source stamp");
        const witness = references[0].texts["experiments/hrpt.edi"];
        const marker = "_data.calc_status\n";
        const start = witness.indexOf(marker) + marker.length;
        verify(start >= marker.length, "I8: calculated data loop has the declared status column");
        const firstRow = witness.substring(start, witness.indexOf("\n", start));
        const cells = firstRow.split(" ");
        const near = cells.slice();
        near[2] = String(Number(cells[2]) * (1 + 1e-14));
        compare(ExperimentText.problem(witness.replace(firstRow, near.join(" ")), witness), "", "I8: harmless last-digit calculated d-spacing variation is portable");
        const far = cells.slice();
        far[2] = String(Number(cells[2]) + 0.001);
        verify(ExperimentText.problem(witness.replace(firstRow, far.join(" ")), witness) !== "", "I8: material calculated d-spacing changes still fail");
        const measured = cells.slice();
        measured[3] = String(Number(cells[3]) + 1);
        verify(ExperimentText.problem(witness.replace(firstRow, measured.join(" ")), witness) !== "", "I8: measured data remains byte-exact");
        const status = cells.slice();
        status[7] = "excl";
        verify(ExperimentText.problem(witness.replace(firstRow, status.join(" ")), witness) !== "", "I8: calculation status remains byte-exact");
        const reflnStart = witness.indexOf("_refln.two_theta\n") + "_refln.two_theta\n".length;
        verify(reflnStart >= "_refln.two_theta\n".length, "I8: calculated reflection loop has the declared angle column");
        const firstRefln = witness.substring(reflnStart, witness.indexOf("\n", reflnStart));
        const refln = firstRefln.split(" ");
        const reflnNear = refln.slice();
        reflnNear[7] = String(Number(refln[7]) * (1 + 1e-14));
        compare(ExperimentText.problem(witness.replace(firstRefln, reflnNear.join(" ")), witness), "", "I8: harmless last-digit reflection variation is portable");
        const reflnFar = refln.slice();
        reflnFar[7] = String(Number(refln[7]) + 0.001);
        verify(ExperimentText.problem(witness.replace(firstRefln, reflnFar.join(" ")), witness) !== "", "I8: material reflection changes still fail");
        verify(!witness.includes("_edi.calc_fingerprint") && !witness.includes("_edi.calc_version"), " unit 0 the Python writer reference carries no retired calculation identity");
        const structureWitness = references[1].texts["structures/si.edi"];
        const atomMarker = "_expanded_atom_site.cluster_id\n";
        const atomStart = structureWitness.indexOf(atomMarker) + atomMarker.length;
        verify(atomStart >= atomMarker.length, ": structure witness declares the expanded-atom columns");
        const atomRow = structureWitness.substring(atomStart, structureWitness.indexOf("\n", atomStart));
        const atomCells = atomRow.split(" ");
        for (const column of [6, 7, 8]) {
            const nearAtom = atomCells.slice();
            nearAtom[column] = String(Number(atomCells[column]) + 1e-13);
            compare(ExperimentText.structureProblem(structureWitness.replace(atomRow, nearAtom.join(" ")), structureWitness), "", ": last-digit Cartesian variation is portable");
            const farAtom = atomCells.slice();
            farAtom[column] = String(Number(atomCells[column]) + 0.001);
            verify(ExperimentText.structureProblem(structureWitness.replace(atomRow, farAtom.join(" ")), structureWitness) !== "", ": material Cartesian changes fail");
        }
        const atomId = atomCells.slice();
        atomId[0] = "changed-id";
        verify(ExperimentText.structureProblem(structureWitness.replace(atomRow, atomId.join(" ")), structureWitness) !== "", ": expanded-atom identity remains byte-exact");
        const atomSpacing = atomCells.join("  ");
        verify(ExperimentText.structureProblem(structureWitness.replace(atomRow, atomSpacing), structureWitness) !== "", ": expanded-atom row spacing remains byte-exact");
        const bondMarker = "_geom_bond.distance\n";
        const bondStart = structureWitness.indexOf(bondMarker) + bondMarker.length;
        verify(bondStart >= bondMarker.length, ": structure witness declares the bond-distance column");
        const bondRow = structureWitness.substring(bondStart, structureWitness.indexOf("\n", bondStart));
        const bondCells = bondRow.split(" ");
        const nearBond = bondCells.slice();
        nearBond[7] = String(Number(bondCells[7]) + 1e-13);
        compare(ExperimentText.structureProblem(structureWitness.replace(bondRow, nearBond.join(" ")), structureWitness), "", ": last-digit bond-distance variation is portable");
        const farBond = bondCells.slice();
        farBond[7] = String(Number(bondCells[7]) + 0.001);
        verify(ExperimentText.structureProblem(structureWitness.replace(bondRow, farBond.join(" ")), structureWitness) !== "", ": material bond-distance changes fail");
        const bondLabel = bondCells.slice();
        bondLabel[3] = "changed-label";
        verify(ExperimentText.structureProblem(structureWitness.replace(bondRow, bondLabel.join(" ")), structureWitness) !== "", ": bond labels remain byte-exact");
        verify(ExperimentText.structureProblem(structureWitness.replace("_geom_bond.distance", "_geom_bond.separation"), structureWitness) !== "", ": structure column declarations remain byte-exact");
        references.forEach((reference, index) => {
            const project = example(index);
            const experiment = project.currentExperiment;
            tryCompare(experiment.pattern, "count", reference.axis.length, 5000, "I9: initial project calculation publishes its pattern");
            const pattern = rows(experiment.pattern);
            compare(pattern.length, reference.axis.length, "I9: pattern point count equals Python calculate");
            for (let point = 0; point < pattern.length; ++point) {
                compare(pattern[point].x, reference.axis[point], "I9: sample axis is unchanged");
                compare(pattern[point].intensityCalc, reference.calculated[point], "I9: every calculated sample equals the unchanged Python surface");
            }
            const expected = Oracle.frozen.examples[index];
            const plain = ExperimentText.withoutEndPoints;
            const given = file => Probe.readFile(ExampleRoots.fixed(expected.id + "/project/" + file));
            const structureFile = "structures/" + expected.structure + ".edi", experimentFile = "experiments/" + expected.experiment + ".edi";
            const structureText = project.currentStructure.text.text;
            compare(ExperimentText.lostEndPoints(structureText, given(structureFile), reference.texts[structureFile]).join("; "), "", "A given 90. stays as typed in the structure Text");
            compare(ExperimentText.structureProblem(plain(structureText), ExperimentText.exactZeros(plain(reference.texts[structureFile]))), "", "I8: structure Text keeps exact writer fields and tolerant calculated columns");
            const frozenExperiment = reference.texts[experimentFile];
            compare(ExperimentText.lostEndPoints(experiment.text.text, given(experimentFile), frozenExperiment).join("; "), "", "A given 0. stays as typed in the experiment Text");
            compare(ExperimentText.problem(plain(experiment.text.text), plain(frozenExperiment)), "", " experiment Text equals Python writer bytes without identity masking");
            const frozenAnalysis = reference.texts["analysis/analysis.edi"];
            verify(frozenAnalysis.includes("_fitting_mode.type single") && !frozenAnalysis.includes("_joint_fit."), "A single fit's analysis text has no weights of a joint fit");
            compare(project.analysis.text.text, frozenAnalysis, "Analysis Text equals the Python writer's bytes");
        });
    }
    function test_encoded_url_and_unused_free_field() {
        Session.openProject(Probe.referenceUrl("p q/project"));
        verify(Session.hasProject, "seam 13: an encoded-space local URL loads successfully");
        compare(Session.project.currentExperiment.name, "hrpt", "seam 13: local path decoding selects the right project");
        Session.openProject(Probe.referenceUrl("unused-free"));
        verify(Session.hasProject, "I15: unused-free witness loads");
        const peak = rows(Session.project.currentExperiment.peak);
        // ADR-0053: the load fixes a free value the profile does not use; ADR-0015 hides such a field while it is fixed.
        verify(!peak.some(r => r.parameter.name === "broad_lorentz_gamma_1"), "I15: a field the profile does not use, fixed on load, is not in the sidebar");
        verify(peak.every(r => r.usedByProfile), "I15: every shown peak field belongs to the profile");
        const listed = rows(Session.project.parameters).find(r => r.parameter.name === "broad_lorentz_gamma_1");
        verify(listed !== undefined && !listed.parameter.free, "I15: Analysis lists the unused field, no longer free");
        compare(listed.parameter.value, 0.1, "I15: the unused field keeps its loaded value");
    }
    function test_loaded_edi_blocks_and_refused_duplicate() {
        Session.createProject("loaded-blocks", " declared .edi input");
        verify(Session.hasProject, "D12: an empty project is available for block loading");
        const project = Session.project;
        verify(project.canLoadStructure, "D12: an empty project permits its first structure");
        const base = "../../../" + ExampleRoots.fixed("pd-neut-cwl_lbco-hrpt_start-2/project/");
        verify(project.loadStructure(Qt.resolvedUrl(base + "structures/lbco.edi")), "D12: a committed .edi structure block loads through the core");
        verify(project.canLoadStructure, "Structure loading: a loaded project permits another distinct structure");
        compare(project.currentStructure.spaceGroup.nameHM, "P m -3 m", "D12: loaded structure categories retain file values");
        verify(project.loadExperiments([Qt.resolvedUrl(base + "experiments/hrpt.edi")]), "D12: a complete .edi experiment loads with its declared type");
        compare(project.currentExperiment.beamModeToken, "constant wavelength", "D12: loaded CW type is preserved");
        const oldCount = rows(project.experiments).length;
        verify(!project.loadExperiments([Qt.resolvedUrl(base + "experiments/hrpt.edi")]), "D12: duplicate block identity is refused");
        compare(rows(project.experiments).length, oldCount, "D12: duplicate refusal does not mutate the collection");
        const tof = "../../../" + ExampleRoots.fixed("pd-neut-tof_si-sepd_start-2/project/");
        verify(project.loadStructure(Qt.resolvedUrl(tof + "structures/si.edi")), "D12: the structure the TOF block links is loaded first");
        verify(project.loadExperiments([Qt.resolvedUrl(tof + "experiments/sepd.edi")]), "D12: a complete TOF .edi block loads without changing its type");
        compare(project.currentExperiment.beamModeToken, "time-of-flight", "D12: the newly loaded experiment becomes current");
        verify(!rows(project.currentExperiment.categories).some(r => r.categoryId === "preferred_orientation"), "I7: selecting the loaded TOF block removes the CW-only category");
        ordered(fieldNames(project.currentExperiment.instrument), Oracle.frozen.instrument.tof, "I7: block-file loading uses the same frozen TOF field expectation");
        verify(!project.loadStructure(Qt.resolvedUrl(base + "structures/lbco.edi")), "Structure loading: a duplicate structure identity is refused without replacement");
        compare(rows(project.structures).length, 2, "D12: a refused duplicate structure preserves the loaded ones");
    }
    function openWishImportTarget() {
        const project = open(ExampleRoots.fixed("pd-neut-tof_ferrite-austenite-beer_joint/project"));
        const structure = ExampleRoots.fixedUrl("pd-neut-tof_ncaf-wish-3bank_start-5/project/structures/ncaf.edi");
        verify(project.loadStructure(structure), "The import target holds the structure linked by the WISH banks: " + Session.lastError);
        return project;
    }
    function test_edi_batch_refusals_are_atomic() {
        const project = openWishImportTarget();
        const before = rows(project.experiments).map(r => r.name);
        const groups = project.experimentGroups.count;
        const current = project.currentExperiment;
        const wish = ExampleRoots.fixedUrl("pd-neut-tof_ncaf-wish-3bank_start-5/project/experiments/wish.edi");
        const banks = ["wish_5_6", "wish_4_7", "wish_2_9"];
        ["d20.cif", "d20.edi"].forEach(file => {
            const watch = Probe.watch(project.experiments);
            verify(!project.loadExperiments([wish, Probe.referenceUrl(file)]), "I18: wrong extension or classic CIF content refuses the entire .edi batch");
            verify(Session.lastError.includes(file), "I18: refusal identifies its offending input: " + Session.lastError);
            ordered(rows(project.experiments).map(r => r.name), before, "I18: failed batch inserts no earlier valid file");
            compare(project.currentExperiment, current, "I18: failed batch preserves current experiment identity");
            onlyEvents(watch, [], "I18: a refused batch emits no model update");
        });
        verify(!project.loadExperiments([wish, wish]), "I18: duplicates within a new batch refuse atomically");
        ordered(rows(project.experiments).map(r => r.name), before, "I18: batch-local duplicate inserts nothing");
        const sessionWatch = Probe.watch(Session);
        const modelWatch = Probe.watch(project.experiments);
        verify(project.loadExperiments([wish]), "I18: the valid grouped NCAF file loads through the GUI view-model: " + Session.lastError);
        ordered(rows(project.experiments).map(r => r.name), before.concat(banks), "Seam 19: all three imported WISH bank IDs follow the existing BEER banks, the highest angle first");
        compare(project.experimentGroups.count, groups + 1, "The single WISH file adds one experiment group");
        verify(banks.includes(project.currentExperiment.name), "A bank from the imported WISH experiment becomes current");
        compare(project.currentExperiment.beamModeToken, "time-of-flight", "I18: loaded type is unchanged");
        const signals = Probe.events(modelWatch);
        verify(signals.modelReset === undefined && signals.layoutChanged === undefined, "I5/I18: block addition extends models without a reset");
        verify(signals.rowsInserted !== undefined, "I18: block addition uses row insertion");
        verify(Probe.events(sessionWatch).projectChanged === undefined, "I5: adding a block cannot replace the whole project");
        verify(rows(project.parameters).some(r => r.path === "experiments[wish_2_9].instrument.calib_d_to_tof_linear"), "seam 5/I18: added bank extends canonical parameter identities");
    }
    function test_add_requires_explicit_complete_experiment_type() {
        const project = openWishImportTarget();
        const before = rows(project.experiments).map(r => r.name);
        const groups = project.experimentGroups.count;
        const current = project.currentExperiment;
        const complete = ExampleRoots.fixedUrl("pd-neut-tof_ncaf-wish-3bank_start-5/project/experiments/wish.edi");
        const dream = ExampleRoots.fixedUrl("pd-neut-tof_diamond-dream_basic/project/experiments/dream.edi");
        const incomplete = [dream].concat(["sample_form", "beam_mode", "radiation_probe", "scattering_type"].map(axis => Probe.referenceUrl("missing-" + axis + ".edi")));
        incomplete.forEach(file => {
            [[file], [complete, file]].forEach(batch => {
                const watch = Probe.watch(project.experiments);
                verify(!project.loadExperiments(batch), "I18/review F1: add-from-file requires all four explicit experiment-type axes");
                verify(Session.lastError.length > 0, "I18: declaration refusal explains the failed input");
                ordered(rows(project.experiments).map(r => r.name), before, "I18: missing type leaves every existing and staged row untouched");
                compare(project.currentExperiment, current, "I18: refused type declaration preserves selection");
                onlyEvents(watch, [], "I18: missing declaration never emits an insertion or reset");
            });
        });
        verify(project.loadExperiments([complete]), "I18: the fully declared NCAF file is the positive control: " + Session.lastError);
        compare(project.experimentGroups.count, groups + 1, "I18: the valid declared file appends exactly one experiment group");
        ordered(rows(project.experiments).map(r => r.name), before.concat(["wish_5_6", "wish_4_7", "wish_2_9"]), "I18: the complete type preserves all three imported bank IDs, the highest angle first");
        const legacy = open(ExampleRoots.fixed("pd-neut-tof_diamond-dream_basic/project"));
        compare(legacy.currentExperiment.beamModeToken, "time-of-flight", "I18 boundary: whole-project loading retains prior loader-derived type behavior");
    }
    function test_nonlocal_urls_preserve_project() {
        const project = example(0);
        ["https://example.org/p", "qrc:/x"].forEach(url => {
            Session.openProject(url);
            compare(Session.project, project, "seam 13: nonlocal URL refusal preserves project identity");
            verify(Session.lastError.includes(url), "seam 13: URL refusal identifies the unsupported URL");
        });
    }
    function test_smoke_all_pages_and_disabled_experiment_type() {
        Oracle.frozen.examples.forEach((expected, index) => {
            example(index);
            ["home", "project", "structure", "experiment", "analysis", "report"].forEach(page => {
                click("appBar.tab." + page);
                if (page !== "home") {
                    ["basic", "text"].forEach(tab => click("sideBar.tab." + tab));
                    if (["structure", "experiment", "analysis"].includes(page))
                        click("sideBar.tab.extras");
                }
            });
            click("appBar.tab.experiment");
            click("sideBar.tab.basic");
            Ui.expandGroup(test, Probe, appWindow, "group.experiments");
            const type = Ui.openExperimentType(test, Probe, appWindow);
            ["sampleForm", "beamMode", "radiationProbe", "scatteringType"].forEach(axis => {
                const control = Ui.experimentTypeField(test, type, axis);
                verify(control !== null, "owner seq 2: experiment axis is a visible combo box: " + axis);
                verify(!control.enabled, "owner seq 2: loaded experiment type cannot be edited: " + axis);
                verify(control.currentIndex !== undefined && control.model !== undefined, "owner seq 2: read-only axes retain the combo-box presentation");
            });
            type.close();
            tryCompare(type, "visible", false, 2000, "The Type popup releases input before the next project");
        });
        compare(appWindow.title, ApplicationInfo.name, "I12: window identity comes from ApplicationInfo");
        compare(ApplicationInfo.name, "EasyDiffraction", "I12: no base fallback brand");
        verify(ApplicationInfo.version.length > 0, "I12: configured app version is present");
    }
    // A scan lists its data files and a series its points, each of them with the project's own experiment.
    function recordedIndex(project, expected) {
        const listed = Oracle.frozen.projects.find(p => p.path === expected.project);
        if (listed !== undefined && (listed.datasets?.length > 0 || listed.series))
            return 0;
        return rows(project.experiments).findIndex(r => r.name === expected.experiment);
    }
    function selectRecordedBank(project, expected) {
        const listed = Oracle.frozen.projects.find(p => p.path === expected.project);
        if (listed !== undefined && listed.series)
            project.currentBank = Oracle.frozen.corpus.filter(c => c.project === expected.project).indexOf(expected);
        tryCompare(project, "calculating", false, 10000, "The selected experiment is read before its fields");
    }
}
