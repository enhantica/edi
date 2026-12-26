// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import OnboardingAcceptance 1.0

TestCase {
    id: test
    name: "DesktopSaveCollision"
    when: windowShown
    required property var inputs
    property var input
    property var reportPage
    property var app
    property var settlements: []
    property bool continued: false
    property bool asksToOverwrite: false

    Component { id: application; Main { width: 1280; height: 900; visible: true } }
    Component { id: reportPageFactory; ReportPage { current: true; width: 1280; height: 900 } }
    Connections {
        target: AppState
        function onSaveAsFinished(saved) { test.settlements.push(saved); }
    }

    function close() {
        if (reportPage)
            reportPage.destroy();
        reportPage = null;
        Session.closeProject();
        if (app)
            app.destroy();
        OnboardingProbe.stopClock();
    }

    function chooseTarget() {
        let chooser;
        tryVerify(() => {
            OnboardingProbe.incubate(app);
            OnboardingProbe.advanceClock(1000);
            chooser = SettingsProof.projectFileDialogs(app, false)[0];
            return chooser !== undefined;
        }, 5000, "The original desktop request opens a real native file chooser");
        asksToOverwrite = !(chooser.options & FileDialog.DontConfirmOverwrite);
        verify(SettingsProof.chooseProjectLocation(chooser, input.target, false),
               "The native chooser delivers the externally authored destination to its accept handler");
    }

    function chooseFormat() {
        const choice = findChild(app, "saveAs.choice");
        verify(choice !== null, "The window has the real save format dialog");
        tryVerify(() => {
            OnboardingProbe.advanceClock(1000);
            return choice.opened;
        }, 5000, "The original action opens the Save project as dialog");
        choice.zip = input.kind !== "folder";
        choice.h5 = input.kind === "h5";
        choice.copy = input.action === "copy";
        choice.accept();
    }

    function windowSave() {
        // These are the production Project menu's dispatch signals. The original Main
        // receivers still open the native chooser and own the write and refusal.
        const copy = input.action === "copy";
        if (input.kind === "h5")
            AppState.saveAsNexusRequested(copy);
        else
            AppState.saveAsFormatRequested(input.kind === "zip", copy);
        chooseTarget();
    }

    function press(name) {
        let control;
        tryVerify(() => {
            OnboardingProbe.incubate(app);
            OnboardingProbe.advanceClock(1000);
            control = findChild(app, name);
            return control && control.enabled;
        }, 5000, "The production window enables the requested action: " + name);
        control.click();
    }

    function start() {
        if (input.route !== "untitled" && input.route !== "create") {
            verify(Session.openProject(input.source), "The source independently opens as a native project: " + Session.lastError);
            if (input.route === "guard" || input.route === "report")
                verify(Session.needsSaveAs, "The read-only source forces the first-save flow without an online example");
        }
        OnboardingProbe.startClock();
        app = application.createObject(null);
        verify(app !== null, "The production Main owns the desktop action");
        OnboardingProbe.incubate(app);
        OnboardingProbe.advanceClock(1000);
        const homeStart = findChild(app, "home.start");
        if (homeStart && homeStart.visible)
            homeStart.click();
        if (input.route === "untitled") {
            AppState.open(AppState.Page.Structure);
            tryVerify(() => Session.untitled && Session.project, 5000, "Opening Structure prepares actual untitled work");
            verify(Session.project.createStructure(), "The unnamed project has a real structure to write");
        }
        if (Session.project) {
            tryCompare(Session.project, "calculating", false, 15000, "The source calculation completes before the save action");
            Session.project.title = input.title;
        }
    }

    function act() {
        switch (input.route) {
        case "guard": {
            AppState.afterChanges(() => test.continued = true);
            const guard = findChild(app, "unsavedChanges");
            verify(guard !== null, "The window has the unsaved-changes guard");
            tryVerify(() => {
                OnboardingProbe.advanceClock(1000);
                return guard.opened;
            }, 5000, "The pending action asks about real unsaved edits");
            guard.accept();
            OnboardingProbe.advanceClock(1000);
            chooseFormat();
            chooseTarget();
            break;
        }
        case "report": {
            const report = Session.project.report;
            reportPage = reportPageFactory.createObject(app.contentItem);
            verify(reportPage !== null, "The actual Report page owns the first export action");
            report.writesHtml = true;
            report.writesPdf = false;
            let saveReport;
            tryVerify(() => {
                OnboardingProbe.incubate(app);
                OnboardingProbe.advanceClock(1000);
                saveReport = findChild(reportPage, "report.save");
                return saveReport && saveReport.enabled;
            }, 5000, "The real Report Export action accepts the first save");
            saveReport.click();
            chooseTarget();
            break;
        }
        case "tutorial": {
            const panel = findChild(app, "tutorialPanel");
            verify(panel !== null, "The window owns the actual tutorial action panel");
            panel.projectSaveFolder = input.parent;
            panel.perform("saved-as:" + input.name);
            break;
        }
        case "ordinary":
            press("appBar.button.save");
            break;
        case "create": {
            AppState.open(AppState.Page.Project);
            press("project.create");
            let form;
            tryVerify(() => {
                OnboardingProbe.advanceClock(1000);
                form = Probe.objectsWithProperty(app, "projectName").find(
                    item => item.objectName === "createProject.dialog" && item.opened);
                return Boolean(form);
            }, 5000, "Create opens its own naming form");
            form.projectParentDirectory = input.parent;
            form.projectName = input.name;
            form.projectTitle = input.title;
            form.standardButton(Dialog.Ok).click();
            OnboardingProbe.advanceClock(1000);
            let question;
            tryVerify(() => {
                OnboardingProbe.advanceClock(1000);
                question = findChild(app, "createProject.replace");
                return question && question.opened;
            }, 5000, "Create still asks its own explicit Replace question before proceeding");
            compare(SettingsProof.text(input.target, "notes.txt"), input.notes, "Create asks before it removes existing bytes");
            question.standardButton(Dialog.Yes).click();
            OnboardingProbe.advanceClock(1000);
            tryCompare(Session.project, "title", input.title, 5000, "Only explicit Replace creates the new project");
            break;
        }
        default:
            windowSave();
        }
    }

    function test_selected_save_data() { return inputs; }

    function test_selected_save(data) {
        input = data;
        settlements = [];
        continued = false;
        finishedTurn = false;
        asksToOverwrite = false;
        try {
            if (input.validCollision) {
                verify(Session.openProject(input.target), "The distinct collision fixture really opens as a project");
                compare(Session.project.title, input.collisionTitle, "The collision has the independent old project's title");
                Session.closeProject();
            }
            start();
            act();
            Qt.callLater(() => test.finishedTurn = true);
            tryCompare(test, "finishedTurn", true, 5000, "The real action's deferred callbacks have entered the event loop");
            const replace = findChild(app, "createProject.replace");
            console.info("SAVE_RESULT " + JSON.stringify({
                tag: data.tag,
                error: Session.lastError,
                settlements: settlements,
                continued: continued,
                replace: Boolean(replace && replace.opened),
                asksToOverwrite: asksToOverwrite,
            }));
            if (input.reopen && !Session.lastError) {
                Session.closeProject();
                verify(Session.openProject(input.target), "The real destination reopens after Save");
                compare(Session.project.title, input.title, "Reopen recovers the independently authored new title");
            }
        } finally {
            close();
        }
    }

    property bool finishedTurn: false
}
