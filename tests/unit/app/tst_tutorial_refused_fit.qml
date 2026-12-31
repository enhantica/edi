// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtTest

import edi.app
import edi.app.test

// A fit the tutorial's Next asks for and that is refused is asked for once: the card says why, no popup covers the page,
// and Next starts the fit once the cause is mended (ADR-0064).
TestCase {
    id: root

    name: "TutorialRefusedFit"
    when: windowShown

    property var window: null
    property var panel: null
    readonly property string nothingFree: "The fit did not run. Select at least one free parameter"

    SignalSpy {
        id: refusals
        signalName: "refused"
    }
    SignalSpy {
        id: questions
        signalName: "oneWayAsked"
    }

    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, "The main window loads");
        window = component.createObject(null);
        window.width = 1440;
        window.height = 900;
        window.visible = true;
        panel = findChild(window, "tutorialPanel");
        verify(panel, "The window has the tutorial panel");
    }
    function cleanupTestCase() {
        window?.destroy();
    }
    function cleanup() {
        findChild(window, "fit.error").close();
        panel.stop();
        tryVerify(() => !panel.opened, 5000, "The tutorial closes");
        if (Session.project.fit.running)
            Session.project.fit.cancel();
        tryVerify(() => !Session.project.fit.running, 20000, "The fit ends");
        findChild(window, "fit.results").close();
        tryVerify(() => !AppState.fitResultsOpen, 5000, "The results close");
        Session.closeProject();
    }

    // A copy of the example, as a fit writes its results into the project.
    function open(name) {
        const copy = TestFiles.copyFolder(ExampleRoots.fixedUrl(`${name}/project`));
        verify(Session.openProject(TestFiles.url(copy)), "The example opens");
        tryVerify(() => Session.project.readyForEdit() && !Session.project.calculating && Session.project.fit.available, 30000, "The example is ready to fit");
        refusals.target = Session.project.fit;
        refusals.clear();
        questions.target = Session.project;
        questions.clear();
    }
    // Fixes every free parameter; the first of them is the answer.
    function fixAll() {
        const parameters = Session.project.parameters;
        let first = null;
        for (let row = 0; row < parameters.rowCount(); ++row) {
            const parameter = parameters.item(row, "parameter");
            if (parameter !== null && parameter.free) {
                first = first ?? parameter;
                parameter.free = false;
            }
        }
        tryVerify(() => !Session.project.fit.available && Session.project.readyForEdit(), 5000, "Nothing is free");
        return first;
    }
    // A lesson at its second step, which asks for `check`.
    function beginLesson(check) {
        const step = (text, asked) => ({
                    "page": "home",
                    "target": "",
                    "files": false,
                    "text": text,
                    "check": asked
                });
        panel.begin({
            "id": "fixture-refused-fit",
            "title": "Test a refused fit",
            "completion": [],
            "steps": [step("Read this note.", ""), step("Run the fit.", check), step("Look at the fit.", "")]
        }, false);
        tryVerify(() => panel.opened, 5000, "The tutorial opens");
        panel.forward();
        compare(panel.step, 1, "The tutorial is at its fit step");
        tryVerify(() => !panel.settling && panel.shownStep === 1, 5000, "The step is shown");
    }

    function test_a_refused_fit_is_asked_for_once_data() {
        return [
            {
                tag: "fit-done"
            },
            {
                tag: "fitted"
            },
            {
                tag: "fit-running"
            }
        ];
    }
    function test_a_refused_fit_is_asked_for_once(data) {
        open("pd-neut-cwl_lbco-hrpt");
        const parameter = fixAll();
        beginLesson(data.tag);
        panel.forward();
        // More than two of the quarter seconds after which a fit is asked for again.
        wait(600);
        compare(refusals.count, 1, "The fit is asked for once");
        verify(!findChild(window, "fit.error").visible, "no popup over the page");
        compare(panel.step, 1, "The tutorial stays at the step");
        verify(panel.waiting, "The tutorial waits for the user");
        compare(panel.waitText, nothingFree, "The card says why the fit did not run");

        // Mended, the card asks for the fit again and Next starts it.
        parameter.free = true;
        tryVerify(() => Session.project.fit.available, 5000, "The fit can run again");
        tryVerify(() => panel.waitText.startsWith("Press Fit in the status bar"), 5000, "The card asks for the fit again");
        panel.forward();
        tryVerify(() => Session.project.fit.running || panel.step === 2, 10000, "Next starts the fit");
        compare(refusals.count, 1, "The fit that can run is not refused");
    }
    function test_the_reason_goes_with_its_step() {
        open("pd-neut-cwl_lbco-hrpt");
        fixAll();
        beginLesson("fit-done");
        panel.forward();
        tryCompare(panel, "waitText", nothingFree, 5000, "The card says why the fit did not run");
        panel.back();
        compare(panel.waitText, "", "The reason goes with its step");
        panel.forward();
        compare(panel.step, 1, "The tutorial is at its fit step again");
        compare(panel.waitText, "", "The old reason does not come back");
        // A fit the user asks for is refused in the popup, as ever.
        Session.project.fit.start();
        tryVerify(() => findChild(window, "fit.error").visible, 5000, "A fit the user asks for says why in the popup");
        compare(panel.waitText, "", "The card does not repeat the popup");
    }
    function test_a_stopped_fit_is_not_started_again() {
        open("pd-neut-cwl_lbco-hrpt");
        beginLesson("fit-done");
        panel.forward();
        tryVerify(() => Session.project.fit.running, 10000, "Next starts the fit");
        Session.project.fit.cancel();
        tryVerify(() => !Session.project.fit.running, 20000, "The fit stops");
        wait(600);
        verify(!Session.project.fit.running, "A stopped fit is not started again");
        compare(panel.step, 1, "The tutorial stays at the step");
        compare(refusals.count, 0, "A stopped fit is no refusal");
    }
    function test_a_question_before_the_fit_is_asked_once() {
        open("pd-neut-cwl_cosio-d20_scan-3f");
        // Fitted once, so the next fit asks before it replaces the results.
        Session.project.fit.start();
        tryVerify(() => Session.project.fit.outcome === "success" && !Session.project.fit.running, 30000, "The first fit succeeds");
        findChild(window, "fit.results").close();
        tryVerify(() => Session.project.readyForEdit(), 5000, "The project is ready again");
        compare(questions.count, 0, "The first fit asks nothing");
        beginLesson("fit-done");
        panel.forward();
        tryVerify(() => questions.count > 0, 10000, "The next fit asks first");
        wait(600);
        compare(questions.count, 1, "The question is asked once");
        compare(panel.step, 1, "The tutorial stays at the step");
    }
}
