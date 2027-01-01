import QtQuick
import QtTest
import edi.app
import CasePinAcceptance 1.0

TestCase {
    id: test
    name: "CaseRegressionPin"
    when: windowShown
    property var appWindow
    Component {
        id: application
        Main {}
    }
    function initTestCase() {
        appWindow = application.createObject(null);
        verify(appWindow !== null, "Gate 2: the app example uses the real production window");
        verify(waitForRendering(appWindow.contentItem), "Gate 2: the headless app renders before opening an example");
    }
    function cleanupTestCase() {
        Session.closeProject();
        appWindow.destroy();
    }
    function finishExample(templateOnly) {
        const identity = CasePinProof.identity();
        verify(identity.length > 0, "Gate 2: the runner declares one concrete case");
        if (String(CasePinProof.project()) !== "") {
            verify(Session.openProject(CasePinProof.project()), "Gate 2: the app opens the fixed project of the requested case: " + Session.lastError);
            verify(Session.hasProject, "Gate 2: the fixed project is the open one");
        } else {
            Session.openExample(identity);
            tryVerify(() => Session.hasProject && Session.openedExample === identity, 10000, "Gate 2: the actual app bundle supplies the requested case");
        }
        tryVerify(() => !Session.project.calculating && CasePinProof.ready(Session.project), 30000, "Gate 2: the actual app finishes its initial calculation before fitting or observing it");
        // One bank only: a scan of several banks would need "joint" here, as in Python.
        if (templateOnly)
            Session.project.analysis.fittingMode = "single";
        verify(CasePinProof.start(Session.project), "Gate 2: the actual app worker accepts the example operation");
        tryCompare(CasePinProof, "completed", true, 3500000, "Gate 2: the real app worker must finish the entire example");
        verify(CasePinProof.writeReceipt(), "Gate 2: the real app result is captured before any rounded Save");
    }
    function test_real_app_example_result() {
        finishExample(false);
    }
    // The pins of some scans are those of their template file fitted alone.
    function test_real_app_template_result() {
        finishExample(true);
    }
}
