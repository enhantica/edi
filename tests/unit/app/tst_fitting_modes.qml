import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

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
        compare(present, expected, "Joint-fit weights require joint mode and several experiments");
    }
    function test_extras_order_data() {
        const single = "tests/fixtures/e04_t1/editable-project";
        const several = ExampleRoots.fixed("pd-neut-tof_ncaf-wish/project");
        const scan = "tests/fixtures/correlations/scan-sequential";
        const scanGroups = ["sequential_fit", "sequential_fit_extract"];
        return [
            {tag: "single", mode: "single", project: single, groups: []},
            {tag: "joint", mode: "joint", project: several, groups: ["joint_fit"]},
            {tag: "independent-experiments", mode: "independent", project: several, groups: ["sequential_fit"]},
            {tag: "sequential", mode: "sequential", project: scan, groups: scanGroups},
            {tag: "independent-scan", mode: "independent", project: scan, groups: scanGroups},
            {tag: "single-from-scan", mode: "single", project: scan, groups: scanGroups},
            {tag: "joint-scan", mode: "joint", project: scan, groups: scanGroups}
        ];
    }
    function test_extras_order(data) {
        const project = SettingsProof.copyProject(Probe.repoUrl(data.project));
        verify(Session.openProject(project), "The Extras-order witness opens a scratch copy of its project");
        Session.project.analysis.fittingMode = data.mode;
        tryCompare(Session.project.analysis, "fittingMode", data.mode, 2000, "The expected fitting mode is active");
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        const page = Ui.page(appWindow);
        Ui.selectSidebarTab(test, page, "extras", null, appWindow);
        const orderedGroups = ["minimizer", "fitting_mode", "joint_fit", "sequential_fit", "sequential_fit_extract", "alias", "constraint"];
        const expected = ["minimizer", "fitting_mode", ...data.groups, "alias", "constraint"];
        verify(waitForPolish(appWindow.contentItem) && waitForRendering(appWindow.contentItem), "The real Analysis Extras rows finish layout");
        const groups = Render.descendants(page).filter(item => item.shownTier === "Extras" && item.shown && Ui.inPane(item) && orderedGroups.includes(item.categoryId));
        const actual = groups.sort((left, right) => left.mapToItem(page, 0, 0).y - right.mapToItem(page, 0, 0).y).map(item => item.categoryId);
        compare(actual, expected, "Fitting and mode-specific groups precede Aliases and Constraints in Analysis Extras");
    }
    function test_single_to_joint_and_undo() {
        open("tests/fixtures/e04_t1/editable-project");
        options([["single", "Single experiment"]]);
        jointCategory(false);
        verify(Session.project.duplicateExperiment(), "The mode witness must grow to several experiments through a real project edit");
        // A multi-experiment project formerly offered Joint and Independent only. Single stays available.
        options([["single", "Single experiment"], ["joint", "Joint: all patterns as one fit"], ["independent", "Independent: each from the same start"]]);
        Session.project.analysis.fittingMode = "joint";
        jointCategory(true);
        // The mode and the added experiment are two edits, each with its own Undo step (ADR-0149).
        Session.project.undo();
        tryCompare(Session.project.analysis, "fittingMode", "single", 2000, "The first Undo must restore the single mode");
        jointCategory(false);
        Session.project.undo();
        tryVerify(() => Probe.rows(Session.project.experiments).length === 1, 2000, "The second Undo must take the added experiment back");
        options([["single", "Single experiment"]]);
        jointCategory(false);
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
