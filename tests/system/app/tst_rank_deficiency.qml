import QtQuick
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

    TestCase {
        id: test
        name: "RankDeficiency"
        when: windowShown

        function cleanupTestCase() {
            Session.closeProject();
            Probe.releaseScratchProjects();
        }
        function test_parameter_table_names_undetermined_uncertainties() {
            const path = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/rank_deficiency/near"));
            verify(Session.openProject(path), "The analytic near-degenerate model opens");
            tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project),
                      20000, "The initial pattern is ready before fitting");
            const group = parameters.createObject(surface, {project: Session.project});
            verify(group !== null && waitForPolish(group),
                   "The visible Analysis parameter group finishes layout");
            tryVerify(() => Session.project.fit.available, 10000,
                      "The real fit action admits the measured analytic model");
            Session.project.fit.start();
            tryVerify(() => !Session.project.fit.running && Session.project.fit.outcome !== "",
                      30000, "The rank-deficient fit delivers its result");
            compare(Session.project.fit.outcome, "success",
                    "The analytic fit succeeds before its uncertainty display is checked");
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
