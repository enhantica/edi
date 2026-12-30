import QtQuick
import ReportAcceptance 1.0
import QtTest
import edi.app
import EdiAcceptance 1.0
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "ResetAndRequired"
    when: windowShown
    property var appWindow
    Component {
        id: application
        Main {}
    }
    function init() {
        Session.closeProject();
        appWindow = application.createObject(null);
        verify(appWindow !== null, "Owner-action actors require the production window");
        verify(waitForRendering(appWindow.contentItem), "The owner-action window must render before input");
    }
    function cleanup() {
        Session.closeProject();
        appWindow.destroy();
    }
    function test_reset_returns_home() {
        verify(Session.openProject(Probe.repoUrl("tests/fixtures/e04_t1/editable-project")), "The reset actor must first open a real project");
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        Ui.click(test, Probe, appWindow, "appBar.button.reset");
        verify(!Session.hasProject, "The reset toolbar action must close its project");
        const tab = Ui.control(Probe, appWindow, "appBar.tab.home");
        verify(tab !== null && tab.checked, "The reset toolbar action must select Home");
        compare(AppState.reached, AppState.Page.Home, "Reset must restore the startup workflow reach");
    }
    function test_required_rule_click() {
        verify(Session.openProject(scanWithRule()), "The required-toggle actor must open independently declared scan rules");
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        Ui.click(test, Probe, appWindow, "sideBar.tab.extras");
        Ui.expandGroup(test, Probe, appWindow, "group.sequential_fit_extract");
        const table = Ui.control(Probe, appWindow, "sequentialExtract.list");
        verify(table !== null, "The scan extraction rule table must be reachable in Extras");
        const rows = Probe.rows(Session.project.analysis.sequentialExtract);
        verify(rows.length > 0, "The scan witness must carry an actual extraction rule");
        compare(rows.map(row => [row.id, row.target, row.pattern, row.required]),
                [["temperature", "diffrn.ambient_temperature", "^TEMP\\s+([0-9.]+)", true]],
                "The project loads exactly the authored temperature rule");
        const cell = Ui.control(Probe, appWindow, "sequentialExtract.required.0");
        const point = Ui.clickPoint(cell);
        verify(point !== null, "The required icon cell must be rendered in its own rule row");
        const before = rows[0].required;
        verify(cell.enabled && cell.fontIcon !== undefined, "The authored required rule is editable");
        verify(/fail|match/i.test(cell.ToolTip.text), "The editable required icon must explain a missing match");
        compare(cell.fontIcon, before ? "toggle-on" : "toggle-off", "The icon starts in the authored state");
        mouseClick(cell, point.x, point.y);
        compare(Probe.rows(Session.project.analysis.sequentialExtract)[0].required, !before, "An editable icon must toggle its own required rule");
        compare(cell.fontIcon, before ? "toggle-off" : "toggle-on", "The editable icon must follow the changed state");
        Session.project.undo();
        compare(Probe.rows(Session.project.analysis.sequentialExtract)[0].required, before, "Undo must restore the editable rule state");
    }

    function scanWithRule() {
        const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/correlations/scan-sequential"));
        const file = "analysis/analysis.edi";
        const original = SettingsProof.text(root, file);
        const rule = ["loop_", "_sequential_fit_extract.id", "_sequential_fit_extract.target",
                      "_sequential_fit_extract.pattern", "_sequential_fit_extract.required",
                      "temperature diffrn.ambient_temperature ^TEMP\\s+([0-9.]+) true"].join("\n");
        verify(original.length > 0 && !original.includes("_sequential_fit_extract.") &&
               SettingsProof.write(root, file, original.trim() + "\n\n" + rule + "\n"),
               "The private scan analysis gets one independently authored rule");
        return root;
    }
}
