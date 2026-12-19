import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "ApplicableFittingModes"
    when: windowShown
    property var appWindow
    Component {
        id: application
        Main {}
    }
    function initTestCase() {
        appWindow = application.createObject(null);
        verify(appWindow !== null, "The fitting-mode witness requires the production window");
        verify(waitForRendering(appWindow.contentItem), "The fitting-mode window must render before input");
    }
    function init() {
        Session.closeProject();
        AppState.reached = AppState.Page.Home;
    }
    function cleanupTestCase() {
        Session.closeProject();
        Probe.releaseScratchProjects();
        appWindow.destroy();
    }
    function open(path) {
        verify(Session.openProject(Probe.repoUrl(path)), "The independent mode witness must open");
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        Ui.click(test, Probe, appWindow, "sideBar.tab.extras");
    }
    function options(expected) {
        const actual = Probe.rows(Session.project.analysis.fittingModeOptions).map(row => [row.token, row.label]);
        compare(JSON.stringify(actual), JSON.stringify(expected), "The selector must offer exactly the applicable tokens with the owner’s descriptive labels");
        Ui.expandGroup(test, Probe, appWindow, "group.fitting_mode");
        const selector = Ui.control(Probe, appWindow, "fittingMode.type");
        verify(selector !== null, "The applicable-mode selector must be exposed in its group");
        compare(selector.enabled, expected.length > 1, "A single applicable mode must be shown disabled");
        if (expected.length === 1) {
            mouseMove(selector.parent, selector.parent.width / 2, selector.parent.height / 2);
            tryVerify(() => Probe.objectsWithProperty(selector.parent, "text").some(item => item.visible && /one experiment|several experiments/.test(item.text)), 3000, "Hovering the disabled mode row must show its explanatory tooltip");
        }
    }
    function jointCategory(expected) {
        const present = Probe.rows(Session.project.analysis.categories).some(row => row.categoryId === "joint_fit");
        compare(present, expected, "The Joint-fit weights group must exist only while joint mode is active");
    }
    function test_single_to_joint_and_undo() {
        open("tests/fixtures/e04_t1/editable-project");
        options([["single", "Single experiment"]]);
        jointCategory(false);
        verify(Session.project.duplicateExperiment(), "The mode witness must grow to several experiments through a real project edit");
        options([["joint", "Joint: all patterns as one fit"], ["independent", "Independent: each from the same start"]]);
        Session.project.analysis.fittingMode = "joint";
        jointCategory(true);
        Session.project.undo();
        tryCompare(Session.project.analysis, "fittingMode", "single", 2000, "Undoing the added experiment must restore the applicable single mode");
        options([["single", "Single experiment"]]);
        jointCategory(false);
    }
    function test_joint_fit_from_analysis_parameters() {
        failOnWarning(/Binding loop detected for property ["'](?:implicit)?width["']/i);
        if (Qt.platform.os === "osx") {
            compare(GraphicsInfo.api, GraphicsInfo.Metal, "The macOS joint fit uses the Metal renderer");
        }
        const copy = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/e04_t1/editable-project"));
        verify(Session.openProject(copy), "The measured project opens in the production window");
        verify(Session.project.duplicateExperiment(), "A second measured bank admits a joint fit");
        Session.project.analysis.fittingMode = "joint";
        compare(Session.project.analysis.fittingMode, "joint", "The analysis uses the joint fitting mode");
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        Ui.selectSidebarTab(test, Ui.page(appWindow), "basic");
        const fit = Session.project.fit;
        tryVerify(() => fit.available && !Session.project.calculating, 10000,
                  "The Analysis page admits the joint fit once both banks are ready");
        let started = false;
        const observe = () => { if (fit.running) started = true; };
        fit.runningChanged.connect(observe);
        Ui.click(test, Probe, appWindow, "statusBar.fit.button");
        tryVerify(() => started, 2000, "The Analysis page starts its real joint fit worker");
        tryCompare(fit, "running", false, 15000, "The joint fit stops normally with Analysis still open");
        fit.runningChanged.disconnect(observe);
        compare(fit.outcome, "success", "The joint fit completes without closing the app or looping on a value cell");
    }
    function test_scan_data() {
        return [
            {
                tag: "sequential",
                mode: "sequential"
            },
            {
                tag: "independent",
                mode: "independent"
            }
        ];
    }
    function test_scan(data) {
        open("tests/fixtures/correlations/scan-" + data.mode);
        options([["sequential", "Sequential: each from the previous"], ["independent", "Independent: each from the same start"], ["joint", "Joint: all patterns as one fit"], ["single", "Single experiment"]]);
        jointCategory(false);
        const other = data.mode === "sequential" ? "independent" : "sequential";
        Session.project.analysis.fittingMode = other;
        compare(Session.project.analysis.fittingMode, other, "Selecting the other scan mode must preserve its stored token");
        jointCategory(false);
        Session.project.analysis.fittingMode = "joint";
        compare(Session.project.analysis.fittingMode, "joint", "The picker selects Joint for a declared scan");
        jointCategory(false);
    }
}
