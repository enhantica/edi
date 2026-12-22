import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/UiInteraction.js" as Ui

TestCase {
    id: test
    name: "RankDeficiency"
    when: windowShown
    property var window
    Component { id: application; Main { width: 1440; height: 900; visible: true } }

    function initTestCase() {
        window = application.createObject(null);
        verify(window !== null, "The rank diagnostic is observed in the production application");
        verify(waitForRendering(window.contentItem), "The application renders before input");
    }
    function cleanupTestCase() {
        Session.closeProject();
        Probe.releaseScratchProjects();
        window.close();
        window.destroy();
    }
    function test_parameter_table_names_undetermined_uncertainties() {
        const path = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/rank_deficiency/near"));
        verify(Session.openProject(path), "The analytic near-degenerate model opens");
        tryVerify(() => window.pagesWanted > 0 && window.pagesBuilt === window.pagesWanted,
                  20000, "The application builds its parameter table");
        tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project),
                  20000, "The initial pattern is ready before fitting");
        Ui.click(test, Probe, window, "appBar.tab.analysis");
        Ui.selectSidebarTab(test, Ui.page(window), "basic");
        tryVerify(() => Session.project.fit.available, 10000,
                  "The real fit action admits the measured analytic model");
        Ui.click(test, Probe, window, "statusBar.fit.button");
        tryVerify(() => !Session.project.fit.running && Session.project.fit.outcome !== "",
                  30000, "The rank-deficient fit delivers its result");
        compare(Session.project.fit.outcome, "success",
                "The analytic fit succeeds before its uncertainty display is checked");
        Probe.visibleDialogs(window).forEach(dialog => dialog.close());
        Ui.expandGroup(test, Probe, window, "group.parameters");
        const group = Ui.find(Ui.page(window), "group.parameters", true);
        verify(group !== null && waitForPolish(group),
               "The visible Analysis parameter group finishes layout");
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
