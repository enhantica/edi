import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0

TestCase {
    name: "CrystalliteShapeFreedom"

    function cleanup() {
        Session.closeProject();
    }

    function shapeRows(experiment, terms) {
        return Probe.rows(experiment.shapeFields).filter(row => terms.includes(row.name));
    }

    function preserved(table, excluded) {
        return Probe.rows(table).filter(row =>
            !["microstructure", "microstructure_shape"].includes(row.category) || !excluded.includes(row.name)
        ).map(row => [row.path, row.parameter.free]).sort((a, b) => String(a[0]).localeCompare(String(b[0])));
    }

    function cases() {
        return JSON.parse(Probe.readReferenceFile("cases.json"));
    }

    function test_sparse_save_data() { return cases().sparse; }
    function test_switch_data() { return cases().switches; }

    function test_sparse_save(input) {
        verify(Session.openProject(Probe.referenceUrl(input.tag + "/starting-project")),
               "The phase model fixture opens through the ordinary app model");
        const saved = Probe.referenceUrl(input.tag + "/saved-project");
        tryVerify(() => !Session.project.calculating, 2000, "The input settles before saving");
        verify(Session.saveAs(saved), "The application saves the complete phase model fixture");
        Session.closeProject();
        verify(Session.openProject(saved), "The app reopens the model-selective save");
        tryVerify(() => !Session.project.calculating, 2000, "The reopened model settles before saving");
        verify(Session.saveAs(Probe.referenceUrl(input.tag + "/reopened-project")),
               "The reopened fixture can be saved through the app again");
    }

    function test_switch(input) {
        const terms = cases().terms;
        verify(Session.openProject(Probe.referenceUrl(input.tag + "/starting-project")),
               "The active phase fixture opens through the ordinary app model");
        const project = Session.project;
        const experiment = project.currentExperiment;
        const groups = Probe.rows(experiment.categories).filter(row =>
            ["microstructure", "sample_broadening"].includes(row.categoryId));
        compare(groups.map(row => [row.categoryId, row.title]),
                [["microstructure", "Peak profile · Microstructure"]],
                "A single microstructure group carries the owner's displayed name");
        compare(experiment.sizeModel, "isotropic", "The model switch begins from Isotropic");
        const excluded = [...terms, "broad_gauss_size", "broad_lorentz_size"];
        const before = preserved(project.parameters, excluded);
        verify(before.some(row => row[1]) && before.some(row => !row[1]),
               "The bystanders have both free and fixed parameters");
        experiment.sizeModel = "shape";
        compare(experiment.sizeModel, "shape", "The app's size model setter selects a shape");

        if (input.allowed.length === 0) {
            experiment.crystalliteShape = input.shape;
            compare(experiment.crystalliteShape, "ellipsoid",
                    "The app refuses a cubic cylinder without changing the selected shape");
            verify(/cylinder.*cubic/i.test(experiment.lastError),
                   "The app's refusal identifies the unavailable shape and symmetry");
            return;
        }
        experiment.crystalliteShape = input.shape;
        compare(experiment.crystalliteShape, input.shape, "The app selects the symmetry-allowed shape");
        compare(preserved(project.parameters, excluded), before,
                "The model selector preserves every unrelated fit flag");
        const rows = shapeRows(experiment, terms);
        const actual = rows.map(row => [row.name, row.parameter.fittable, row.parameter.free])
                           .sort((a, b) => a[0].localeCompare(b[0]));
        const expected = input.allowed.sort().map(name => [name, true, false]);
        compare(actual, expected, "The app exposes just the independent shape terms and starts them fixed");
        rows.forEach(row => row.parameter.free = true);
        compare(shapeRows(experiment, terms).filter(row => row.parameter.free).map(row => row.name).sort(),
                input.allowed, "Every independent shape flag can be freed in the app");
        const saved = Probe.referenceUrl(input.tag + "/saved-project");
        tryVerify(() => !project.calculating, 2000, "The shape edit settles before saving");
        verify(Session.saveAs(saved), "The application saves the edited shape");
        Session.closeProject();
        verify(Session.openProject(saved), "The app reopens the saved shape");
        const reopened = Session.project;
        compare(shapeRows(reopened.currentExperiment, terms).filter(row => row.parameter.free)
                    .map(row => row.name).sort(),
                input.allowed, "The reopened app model retains exactly the independent free terms");
        compare(preserved(reopened.parameters, excluded), before,
                "The application save preserves the unrelated fit flags");
    }
    function test_neutral_model_switch_data() { return cases().neutral; }
    function test_unavailable_pattern_data() { return cases().refusals; }
    function test_model_catalogues_data() { return cases().catalogue; }
    function test_removed_ellipsoidal_form_data() { return cases().catalogue; }

    function test_model_catalogues(input) {
        const experiment = activePattern(input);
        const labelled = model => Probe.rows(model).map(row => [row.token, row.label]);
        compare(labelled(experiment.sizeModelOptions), cases().sizeOptions,
                "The size selector offers None first, followed by the five declared size models");
        compare(labelled(experiment.strainModelOptions), cases().strainOptions,
                "The strain selector offers None first, followed by Isotropic and Stephens");
    }

    function test_removed_ellipsoidal_form(input) {
        const experiment = activePattern(input);
        verify("sizeModelOptions" in experiment, "The active app model exposes its size selector");
        verify(!("ellipsoidalFormOptions" in experiment),
               "The merged Ellipsoid has no Ellipsoidal form selector");
    }

    function test_uniaxial_forms_data() { return cases().catalogue; }
    function test_shape_axis_column_data() { return cases().catalogue; }
    function test_imported_form_label_data() { return cases().importedForms; }

    function phaseChoices(experiment, phase) {
        const row = Probe.rows(experiment.microstructureTable).find(item => item.structureId === phase);
        verify(row !== undefined, "Each phase supplies the production table's Form cell");
        return row.choices;
    }

    function test_uniaxial_forms(input) {
        const experiment = activePattern(input);
        compare(experiment.selectMicrostructure("phase", "size_model", "uniaxial"), "",
                "The Form options are observed on a manually selected Uniaxial model");
        const choices = phaseChoices(experiment, "phase");
        verify(!choices.form_readonly, "All three physical forms are editable");
        const expected = [["needle", "Needle"], ["platelet", "Platelet"], ["spheroid", "Spheroid"]];
        const options = Array.from(choices.form_options).sort();
        compare(options.map(token => [token, Session.optionLabel("microstructure." + choices.form_item, token)]),
                expected, "The Uniaxial Form cell offers Platelet, Needle and Spheroid");
        for (const [token] of expected) {
            compare(experiment.selectMicrostructure("phase", choices.form_item, token), "",
                    "Each named physical form can be selected by hand");
            compare(phaseChoices(experiment, "phase").form, token,
                    "The app's Form cell reports the newly selected form");
        }
    }

    function test_shape_axis_column(input) {
        const experiment = activePattern(input);
        compare(experiment.selectMicrostructure("phase", "size_model", "shape"), "",
                "The two-phase table uses a size model with a shape");
        compare(experiment.selectMicrostructure("phase", "shape", "cylinder"), "",
                "The orthorhombic cylinder supplies an editable shape axis");
        const columns = ["size_model", "form", "shape_axis", "strain_model"];
        compare(Array.from(experiment.microstructureTable.choiceColumns), columns,
                "The Microstructure table places Shape axis immediately after Form");
        verify(["a", "b", "c"].includes(phaseChoices(experiment, "phase").shape_axis),
               "The orthorhombic cylinder receives its shape axis in that column");
        verify(!phaseChoices(experiment, "spectator").shape_axis,
               "An isotropic phase has no applicable shape axis in the same column");
        compare(experiment.selectMicrostructure("phase", "size_model", "isotropic"), "",
                "Both phases can return to size models without a shape axis");
        compare(Array.from(experiment.microstructureTable.choiceColumns), columns,
                "Shape axis keeps its column when no phase uses it");
        verify(!phaseChoices(experiment, "phase").shape_axis,
               "The edited phase now has no applicable shape axis either");
    }

    function test_imported_form_label(input) {
        verify(Session.openProject(Probe.referenceUrl(input.tag + "/" + input.source)),
               "The app opens the independent source with an imported size law");
        const experiment = Session.project.currentExperiment;
        const rows = Probe.rows(experiment.microstructureTable);
        compare(rows.length, 1, "The imported file has one linked phase in the real table");
        const choices = rows[0].choices;
        const label = Session.optionLabel("microstructure." + choices.form_item, choices.form);
        if (input.model === "uniaxial") {
            compare([choices.size_model, choices.form, label], ["uniaxial", "spheroid", "Spheroid"],
                    "The imported uniaxial form is named Spheroid in its Form cell");
            verify(!choices.form_readonly && Array.from(choices.form_options).includes("spheroid"),
                   "The imported Spheroid remains an editable physical form");
        } else {
            compare(choices.size_model, "ellipsoid", "The source tensor stays an Ellipsoid");
            verify(choices.form_readonly, "A distinct imported tensor frame is read-only");
            verify(label.length > 0 && !/gsas|full[\s_-]*prof/i.test(label),
                   "The imported Ellipsoid frame has a mathematical label in the Form cell");
        }
    }

    function test_uniaxial_axis_admission_data() { return cases().axes; }

    function test_uniaxial_axis_admission(input) {
        const experiment = activePattern(input);
        compare(experiment.selectMicrostructure("phase", "size_model", "uniaxial"), "",
                "The monoclinic phase has an admitted starting direction");
        const starting = phaseChoices(experiment, "phase").shape_axis;
        verify(typeof starting === "string" && starting.length > 0,
               "The working phase exposes an actual axis in its table row");
        const refusal = experiment.selectMicrostructure("phase", "axis", "[" + input.axis.join(" ") + "]");
        const displayed = phaseChoices(experiment, "phase").shape_axis;
        if (input.valid) {
            compare(refusal, "", "The reciprocal ac plane contains allowed nonprincipal directions");
            compare(displayed.replace(/[^0-9-]/g, ""), input.axis.join(""),
                    "The app's table reports the accepted direction without rounding");
        } else {
            verify(/axis|equivalent reflections|Laue class/i.test(refusal),
                   "The typed axis edit must refuse a direction outside the integer and symmetry domain");
            compare(displayed, starting, "A refused axis edit leaves the previous direction active");
        }
    }

    function activePattern(input) {
        verify(Session.openProject(Probe.referenceUrl(input.tag + "/starting-project")),
               "The phase fixture opens through the ordinary app model");
        const experiment = Session.project.currentExperiment;
        experiment.broadeningPhase = "phase";
        compare(experiment.broadeningPhase, "phase", "The switch edits the intended phase");
        tryVerify(() => !Session.project.calculating && !experiment.pattern.stale, 3000,
                  "The working pattern has been published before the model edit");
        return experiment;
    }

    function checkedRows(experiment, phases) {
        const pattern = experiment.pattern;
        verify(pattern.calculationError === "", "The calculated curve is unavailable: " + pattern.calculationError);
        const rows = Probe.rows(pattern);
        verify(rows.length > 100 && rows.every(row => Number.isFinite(row.intensityCalc)
               && Number.isFinite(row.residual)), "Every observation has a finite curve and residual");
        verify(Probe.rows(experiment.reflections).length > 0, "The pattern keeps its Bragg reflections");
        compare(pattern.componentNames.length, phases, "The curve contains every linked phase");
        verify(rows.every(row => row.componentIntensities.length === phases
               && row.componentIntensities.every(Number.isFinite)), "Each phase publishes finite intensities");
        const curves = Array.from({length: phases}, (_, phase) =>
            rows.map(row => row.componentIntensities[phase]));
        verify(curves.every(curve => curve.some(value => value > 0)),
               "Each linked phase has positive Bragg signal");
        return {x: rows.map(row => row.x), curves: [rows.map(row => row.intensityCalc), ...curves]};
    }

    function test_neutral_model_switch(input) {
        const experiment = activePattern(input);
        const before = checkedRows(experiment, input.phases);
        let published = false;
        Session.project.recalculated.connect(() => published = true);
        const key = input.family === "size" ? "sizeModel" : "strainModel";
        verify(experiment[key] !== input.model, "The selector begins at a different model");
        const original = experiment[key];
        experiment[key] = input.model;
        if (input.cubicUniaxial) {
            compare(experiment[key], original, "An axis that breaks cubic symmetry leaves the old model selected");
            verify(/axis.*Laue class.*equivalent reflections/i.test(experiment.lastError),
                   "The rejected axis names the class and its equivalent reflections");
        } else {
            compare(experiment[key], input.model, "The app selects the requested model: " + experiment.lastError);
            tryVerify(() => published && !Session.project.calculating, 3000,
                      "The changed model must publish a new calculation outcome");
        }
        const after = checkedRows(experiment, input.phases);
        compare(after.x, before.x, "The model switch does not change observation coordinates");
        for (let column = 0; column < before.curves.length; column++) {
            const y = before.curves[column];
            const actual = after.curves[column];
            const norm = y.reduce((sum, value) => sum + value * value, 0);
            const squared = y.reduce((sum, value, index) => sum + (actual[index] - value) ** 2, 0);
            verify(Math.sqrt(squared / norm) <= 1e-8,
                   "Untouched model terms preserve the total and individual phase profiles");
        }
    }

    function test_unavailable_pattern(input) {
        const experiment = activePattern(input);
        checkedRows(experiment, input.phases);
        const tau = shapeRows(experiment, ["size_tau"])[0].parameter;
        tau.value = 2;
        compare(tau.value, 2, "The invalid value reaches the model and its physical calculation");
        const diagnostic = () => [experiment.pattern.calculationError, experiment.lastError,
            Session.project.lastError, Session.project.fit.unavailableReason].join(" ");
        tryVerify(() => !Session.project.calculating && /tau.*(?:outside|must be|bound)/i.test(diagnostic()),
                  3000, "An unavailable calculated curve must explain its physical domain error");
        const fit = Session.project.fit;
        fit.start();
        tryVerify(() => !fit.running, 3000, "The refused fit returns control to the user");
        verify(!/success|^(?:done|converged)$/i.test(fit.status)
               && !/success|^(?:done|converged)$/i.test(fit.outcome),
               "The app does not report Success for an unavailable pattern");
        verify(/tau.*(?:outside|must be|bound)/i.test(diagnostic()),
               "The physical reason for the unavailable pattern stays visible after trying a fit");
    }
}
