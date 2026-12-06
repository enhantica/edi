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
    function test_size_catalogue_data() { return cases().catalogue; }
    function test_removed_ellipsoidal_form_data() { return cases().catalogue; }

    function test_size_catalogue(input) {
        const experiment = activePattern(input);
        const ordered = rows => rows.sort((a, b) => a[0].localeCompare(b[0]));
        compare(ordered(Probe.rows(experiment.sizeModelOptions).map(row => [row.token, row.label])),
                ordered(cases().sizeOptions), "The size selector offers the five declared models");
    }

    function test_removed_ellipsoidal_form(input) {
        const experiment = activePattern(input);
        verify("sizeModelOptions" in experiment, "The active app model exposes its size selector");
        verify(!("ellipsoidalFormOptions" in experiment),
               "The merged Ellipsoid has no Ellipsoidal form selector");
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
