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
}
