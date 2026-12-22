import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/UiInteraction.js" as Ui

Item {
    id: surface
    width: 900
    height: 550
    Component { id: parameters; ParametersGroup { width: 900; tableViewportHeight: 450 } }

    Component { id: momentPanel; AtomSiteMomentGroup { width: 900 } }

    TestCase {
        id: test
        name: "RankDeficiency"
        when: windowShown

        function cleanupTestCase() {
            Session.closeProject();
            Probe.releaseScratchProjects();
        }
        function displayTable(category, name) {
            const group = createTemporaryObject(parameters, surface, {project: Session.project});
            verify(group !== null && waitForPolish(group), "The production Analysis table lays out");
            const table = Ui.find(group, "parameters.list", true);
            verify(table !== null, "The production parameters view is available");
            table.sourceModel.categoryFilter = category;
            table.sourceModel.variability = ParameterFilterModel.All;
            for (let reason = 1; reason <= 4; ++reason)
                table.sourceModel.setShownGroup(reason, true);
            return () => {
                const index = Probe.rows(table.sourceModel).findIndex(row => row.name === name);
                verify(index >= 0, "The authored free field is present in Analysis");
                table.positionViewAtIndex(index, ListView.Contain);
                tryVerify(() => table.itemAtIndex(index) !== null, 1000,
                          "The actual row is instantiated");
                const error = Ui.find(table.itemAtIndex(index), "parameters.su." + index, true);
                verify(error !== null, "Analysis exposes the field's uncertainty cell");
                return error;
            };
        }

        function openDisplayWitness(folder) {
            verify(Session.openProject(Probe.referenceUrl(folder)),
                   "The independent display witness opens");
            tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project),
                      5000, "The measured pattern is ready for its real fit");
        }

        function fitDisplayWitness() {
            Preferences.engineThreads = 1;
            tryVerify(() => Session.project.fit.available, 5000,
                      "The application admits the measured analytic witness");
            Session.project.fit.start();
            tryVerify(() => !Session.project.fit.running && Session.project.fit.outcome !== "",
                      10000, "The real fit publishes a terminal result");
            compare(Session.project.fit.outcome, "success", "The display uses a successful fit");
        }

        function test_fitted_uncertainty_summary() {
            openDisplayWitness("display-project");
            const error = displayTable("background", "coef");
            verify(error().text.toLowerCase() !== "undetermined",
                   "A free unfitted coefficient has no uncertainty warning");
            fitDisplayWitness();
            const row = Probe.rows(Session.project.fit.results).find(item =>
                item.metric.toLowerCase() === "undetermined");
            verify(row !== undefined && /coef/i.test(row.value),
                   "The fit summary names the constant coefficient with fitted zero s.u.");
            compare(error().text.toLowerCase(), "undetermined",
                    "The Analysis uncertainty cell agrees with the fit summary");
        }

        function test_fitted_uncertainty_width() {
            openDisplayWitness("display-project");
            const error = displayTable("background", "coef");
            const before = error().width;
            fitDisplayWitness();
            verify(Session.project.fit.anyUndefinedSu,
                   "A fitted zero s.u. enables the Analysis warning width");
            tryVerify(() => error().width > before, 1000,
                      "The actual uncertainty column widens for its fitted warning");
            compare(error().text.toLowerCase(), "undetermined",
                    "The widened cell shows the fitted uncertainty warning");
        }

        function checkMomentTooltip() {
            const error = displayTable("atom_site_moment", "crystalaxis_x");
            const group = createTemporaryObject(momentPanel, surface,
                {structure: Session.project.currentStructure, options: Session.project.structureViewOptions});
            verify(group !== null && waitForPolish(group), "The fitted moments table lays out");
            const modulus = findChild(group, "atomSiteMoment.modulus.0");
            verify(modulus !== null, "The oblique fitted moment has a rendered modulus tooltip");
            verify(modulus.ToolTip.text.toLowerCase().includes("undetermined"),
                   "The propagated modulus tooltip names the undetermined fitted uncertainty");
            compare(error().text.toLowerCase(), "undetermined",
                    "Analysis and the moment tooltip agree on the fitted moment uncertainty");
        }

        function test_fitted_uncertainty_moment() {
            openDisplayWitness("moment");
            fitDisplayWitness();
            checkMomentTooltip();
        }

        function test_fitted_uncertainty_reopened_moment() {
            openDisplayWitness("saved");
            checkMomentTooltip();
        }

        function test_parameter_table_names_undetermined_uncertainties() {
            const path = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/rank_deficiency/near"));
            verify(Session.openProject(path), "The analytic near-degenerate model opens");
            tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project),
                      20000, "The initial pattern is ready before fitting");
            const group = parameters.createObject(surface, {project: Session.project});
            verify(group !== null && waitForPolish(group),
                   "The visible Analysis parameter group finishes layout");
            fitDisplayWitness();
            const table = Ui.find(group, "parameters.list", true);
            verify(table !== null, "The real Analysis parameter table is present");
            table.sourceModel.categoryFilter = "background";
            table.sourceModel.variability = ParameterFilterModel.All;
            for (let reason = 1; reason <= 4; ++reason)
                table.sourceModel.setShownGroup(reason, true);
            const rows = Probe.rows(table.sourceModel);
            compare(rows.filter(row => row.name === "coef").length, 2,
                    "The analytic model has exactly two coefficient rows");
            const indices = ["1", "2"].map(label => rows.findIndex(
                row => String(row.rowLabel) === label && row.name === "coef"));
            verify(indices.every(index => index >= 0),
                   "The table exposes both independently named coefficient rows");
            for (const index of indices) {
                table.positionViewAtIndex(index, ListView.Contain);
                tryVerify(() => table.itemAtIndex(index) !== null, 1000,
                          "The fitted coefficient row is instantiated");
                const error = Ui.find(table.itemAtIndex(index), "parameters.su." + index, true);
                verify(error !== null, "The real table row exposes its standard uncertainty");
                compare(error.text.toLowerCase(), "undetermined",
                        "The app names the undetermined uncertainty instead of a finite error");
            }
        }
    }
}
