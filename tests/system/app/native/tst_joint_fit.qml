import "../../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../../unit/app/UiInteraction.js" as Ui

TestCase {
    id: test
    name: "JointFitFromAnalysis"
    when: windowShown
    property var appWindow

    Component {
        id: application
        Main {}
    }

    function initTestCase() {
        appWindow = application.createObject(null);
        verify(appWindow !== null, "The joint fit requires the production window");
        verify(waitForRendering(appWindow.contentItem), "The joint-fit window must render before input");
    }

    function cleanupTestCase() {
        Session.closeProject();
        Probe.releaseScratchProjects();
        appWindow.destroy();
    }

    function test_joint_fit_from_analysis_parameters() {
        failOnWarning(/Binding loop detected for property ["'](?:implicit)?width["']/i);
        if (Qt.platform.os === "osx") {
            compare(appWindow.contentItem.GraphicsInfo.api, GraphicsInfo.Metal, "The macOS joint fit uses the Metal renderer");
        }
        const copy = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-cwl_lbco-hrpt/project"));
        verify(Session.openProject(copy), "The measured project opens in the production window");
        verify(Session.project.duplicateExperiment(), "A second measured bank admits a joint fit");
        Session.project.analysis.fittingMode = "joint";
        compare(Session.project.analysis.fittingMode, "joint", "The analysis uses the joint fitting mode");
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        Ui.selectSidebarTab(test, Ui.page(appWindow), "basic");
        const fit = Session.project.fit;
        tryVerify(() => fit.available && !Session.project.calculating, 10000, "The Analysis page admits the joint fit once both banks are ready");
        let started = false;
        const observe = () => {
            if (fit.running)
                started = true;
        };
        fit.runningChanged.connect(observe);
        Ui.click(test, Probe, appWindow, "statusBar.fit.button");
        tryVerify(() => started, 2000, "The Analysis page starts its real joint fit worker");
        tryCompare(fit, "running", false, 15000, "The joint fit stops normally with Analysis still open");
        fit.runningChanged.disconnect(observe);
        compare(fit.outcome, "success", "The joint fit completes without closing the app or looping on a value cell");
    }
}
