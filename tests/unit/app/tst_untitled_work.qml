// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "NativeTurn.js" as Turn
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

TestCase {
    id: test
    name: "UntitledWork"
    when: windowShown
    property var app
    property string selected: ""
    readonly property url linkedInput: Probe.repoUrl("tests/fixtures/report_evolution/project/scan/point1.dat")
    Component {
        id: application
        Main {}
    }
    function initTestCase() {
        RunLog.dismissCrash();
    }
    function init() {
        selected = Turn.begin(test, Probe, message => test.warn(message));
        Session.closeProject();
        AppState.reset();
        app = application.createObject(null, {
            width: 1280,
            height: 900,
            visible: true
        });
        verify(app && waitForRendering(app.contentItem), "Untitled work uses the rendered production window");
        app.requestActivate();
        if (Ui.control(Probe, app, "home.start"))
            Ui.click(test, Probe, app, "home.start");
        Ui.click(test, Probe, app, "appBar.tab.project");
    }
    function cleanup() {
        if (app) {
            const dialogs = Probe.objectsWithProperty(app, "opened").filter(item => item.opened && typeof item.reject === "function");
            for (const dialog of dialogs) {
                dialog.reject();
                tryCompare(dialog, "visible", false, 2000, "The rejected form closes before its window is destroyed");
            }
            Session.closeProject();
            app.destroy();
        }
        app = null;
        Turn.end(selected, message => test.warn(message));
    }
    function draft() {
        verify(Session.project === null, "Opening Project alone creates no work container");
        AppState.open(AppState.Page.Structure);
        tryVerify(() => Session.project !== null, 2000, "Opening Structure supplies the unnamed work");
        verify(Session.untitled && Session.needsSaveAs, "Untitled work has no owned saved destination");
        verify(AppState.structurePageEnabled && !AppState.experimentPageEnabled, "Experiment waits for the first structure");
        return Session.project;
    }
    function work() {
        const p = draft();
        Ui.click(test, Probe, app, "appBar.tab.structure");
        createItem("structures");
        tryCompare(p.structures, "count", 1, 2000, "Structure is usable before a project is named");
        p.currentStructure.cell.lengthA.value = 7.125;
        verify(AppState.experimentPageEnabled, "Adding a structure enables Experiment before naming the project");
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        createItem("experiments");
        tryCompare(p.experiments, "count", 1, 2000, "Experiment is usable before a project is named");
        verify(p.modified, "Actual untitled edits enable ordinary Save and unsaved-work protection");
        return p;
    }
    function createItem(group) {
        Ui.click(test, Probe, app, group + ".create");
        let dialog;
        tryVerify(() => {
            dialog = Ui.itemsWithProperty(Ui.windowRoot(app), "owner").map(item => item.owner)
                .find(owner => owner && owner.objectName === group + ".createDialog" && owner.opened);
            return !!dialog;
        }, 2000, "Create opens the real " + group + " form");
        press(dialog.standardButton(Dialog.Ok));
        tryCompare(dialog, "visible", false, 2000, "Confirming the " + group + " form closes it");
    }
    function creation() {
        let dialog;
        tryVerify(() => {
            dialog = Probe.objectsWithProperty(app, "projectName").find(item => item.objectName === "createProject.dialog" && item.opened);
            return !!dialog;
        }, 3000, "The first Save opens the real Create project dialog");
        return dialog;
    }
    function press(item) {
        Ui.scrollIntoView(item);
        app.update();
        verify(waitForRendering(app.contentItem), "The dialog control is rendered before real input");
        const point = Ui.clickPoint(item);
        verify(point && item.enabled, "The real dialog control receives pointer input");
        mouseClick(item, point.x, point.y);
    }
    function fill(dialog) {
        const parent = SettingsProof.emptyDirectory();
        dialog.projectParentDirectory = String(parent);
        for (const row of [["name", "lbco_hrpt-7"], ["title", "Neutron work before Save"], ["authors", "Ada Example; Lin Example"], ["description", "Unsaved cobalt study"]]) {
            const field = findChild(dialog, "createProject." + row[0]);
            verify(field !== null, "Create exposes the actual " + row[0] + " editor");
            press(field);
            keyClick(Qt.Key_A, Qt.ControlModifier);
            verify(SettingsProof.type(field, row[1]), "Real keyboard input supplies the requested " + row[0]);
            compare(field.text, row[1], "The dialog retains the literal entered " + row[0]);
        }
        return SettingsProof.childUrl(parent, "lbco_hrpt-7");
    }
    function test_a_structure_and_experiment_before_create() {
        const p = work();
        Ui.click(test, Probe, app, "appBar.tab.project");
        verify(Session.project === p && Session.needsSaveAs, "Navigating all usable tabs keeps the same untitled work");
        compare(p.currentStructure.cell.lengthA.value, 7.125, "Navigation retains the nontrivial scientific edit");
        const destination = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/report_evolution/project"));
        const naming = Session.beginUntitled("save");
        const settlements = [];
        let opened = false;
        const settle = (operation, state, why) => {
            settlements.push([operation, state, why]);
            if (operation === naming && state === "superseded")
                opened = Session.openProject(destination);
        };
        Session.saveSettled.connect(settle);
        try {
            Session.closeProject();
        } finally {
            Session.saveSettled.disconnect(settle);
        }
        compare(settlements, [[naming, "superseded", ""]], "Replacing the original owner settles its naming operation once");
        verify(opened, "A newer replacement is accepted synchronously from the settlement notification");
        verify(Session.project !== null && Session.project !== p && !Session.untitled,
               "The older close cannot retire the project a newer replacement just opened");
    }
    function test_b_first_save_names_and_preserves_work() {
        work();
        Ui.click(test, Probe, app, "appBar.button.save");
        const dialog = creation(), folder = fill(dialog);
        const id = Session.untitledOperationId;
        verify(id > 0, "The real Save starts a naming operation");
        compare(dialog.untitledId, id, "First Save opens Create with the same operation");
        const settlements = [];
        const settled = (operation, state, why) => settlements.push({
            operation, state, why, written: SettingsProof.fileObservation(folder, "project.edi").exists
        });
        Session.saveSettled.connect(settled);
        try {
            compare(Session.beginUntitled("save"), id, "A repeated Save while asking reuses the operation");
            compare(settlements.length, 0, "Repeated Save does not settle the form that is still asking");
            verify(!SettingsProof.fileObservation(folder, "project.edi").exists,
                   "Filling the form does not publish a project early");
            press(dialog.standardButton(Dialog.Ok));
            tryVerify(() => Session.project && !Session.needsSaveAs && !Session.project.modified, 5000,
                      "Create after first Save commits the existing untitled work");
            Session.rejectUntitled(id);
            compare(settlements, [{operation: id, state: "saved", why: "", written: true}],
                    "First Save settles once and only after the project files exist");
        } finally {
            Session.saveSettled.disconnect(settled);
        }
        const owner = Session.project;
        const stale = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "stale-create");
        const outcome = Session.createProjectWithOutcome("stale-create", "", SettingsProof.localPath(stale),
                                                         "", "", "", false, "", false, id);
        verify(!outcome.saved, "A delayed Create answer cannot save after its naming operation settles");
        verify(Session.project === owner && Session.project.name === "lbco_hrpt-7",
               "The settled request may neither replace nor rename the adopted project");
        verify(!SettingsProof.fileObservation(stale, "project.edi").exists,
               "A delayed naming answer writes nothing at its obsolete destination");
        verify(Session.openProject(folder), "The first saved project reopens through the real loader");
        compare(Session.project.name, "lbco_hrpt-7", "The short name becomes the saved project name");
        compare(Session.project.title, "Neutron work before Save", "First Save retains the entered title");
        compare(Session.project.authors, "Ada Example; Lin Example", "First Save retains separated authors");
        compare(Session.project.description, "Unsaved cobalt study", "First Save retains the description");
        compare(Session.project.structures.count, 1, "Naming an untitled project does not replace its structure");
        compare(Session.project.experiments.count, 1, "Naming an untitled project does not replace its experiment");
        compare(Session.project.currentStructure.cell.lengthA.value, 7.125, "First Save and reopen preserve the independent scientific edit");
    }
    function test_c_cancel_first_save_keeps_work() {
        const p = work();
        Ui.click(test, Probe, app, "appBar.button.save");
        const dialog = creation();
        const first = dialog.untitledId;
        const settlements = [];
        const settled = (operation, state, why) => settlements.push([operation, state, why]);
        Session.saveSettled.connect(settled);
        try {
            compare(first, Session.untitledOperationId, "The form carries the current Save operation");
            keyClick(Qt.Key_Escape);
            tryCompare(dialog, "visible", false, 2000, "Escape cancels first Save through the real dialog");
            compare(settlements, [[first, "rejected", ""]], "Escape settles the original Save exactly once");
            Ui.click(test, Probe, app, "appBar.button.save");
            const second = creation().untitledId;
            verify(second > 0 && second !== first, "Retry opens a new operation");
            const successor = Session.beginUntitled("manual-create");
            verify(successor > 0 && successor !== second, "A different Create origin supersedes the pending Save");
            const location = String(SettingsProof.emptyDirectory());
            verify(!Session.acceptUntitled(second, "stale-save", "", location, "", "", false),
                   "The replaced Save's late acceptance cannot publish");
            Session.rejectUntitled(second);
            compare(Session.untitledOperationId, successor, "A stale close cannot dismiss the successor");
            Session.rejectUntitled(successor);
            compare(settlements, [[first, "rejected", ""], [second, "superseded", ""], [successor, "rejected", ""]],
                    "Rejection and supersession settle only their own operation once");
        } finally {
            Session.saveSettled.disconnect(settled);
        }
        verify(Session.project === p && p.modified && Session.needsSaveAs, "Cancelling first Save preserves dirty untitled work");
        compare(p.currentStructure.cell.lengthA.value, 7.125, "Cancelling naming loses no scientific edit");
        linkedPolicy(p);
    }
    function loadLinked(p, file) {
        const loads = [];
        const loaded = (operation, success) => loads.push([operation, success]);
        const previousOptions = Preferences.askDataLoadOptions;
        Preferences.askDataLoadOptions = true;
        p.dataLoadSettled.connect(loaded);
        try {
            verify(p.loadDatasets(p.currentExperiment, [file], false, false, []),
                   "The original project starts loading a measured file that stays linked outside it");
            const operation = p.startedDataLoad();
            verify(operation > 0, "The measured file has its own native load operation");
            tryVerify(() => p.dataLoadQuestion.active, 5000, "The native read reaches its measured-data options");
            compare(loads.length, 0, "The linked file is still unpublished while options are pending");
            verify(p.applyDataLoadDefaults(false), "Confirming the load options starts publication of the linked file");
            tryVerify(() => loads.length > 0, 10000, "The native loader settles before First Save begins");
            compare(loads, [[operation, true]], "The owning load publishes the measured linked file exactly once");
        } finally {
            p.dataLoadSettled.disconnect(loaded);
            Preferences.askDataLoadOptions = previousOptions;
        }
        tryCompare(p, "calculating", false, 5000, "Calculation settles after the linked data is loaded");
        verify(p.hasLinkedData(), "The measured file remains external to the project");
    }
    function linkedPolicy(p) {
        loadLinked(p, linkedInput);
        p.includeDataOnSave = "ask";
        const plan = p.saveDataPlan(true);
        verify(plan.linked && plan.ask, "The loaded external data and Ask policy require a First Save question");
        const parent = SettingsProof.emptyDirectory();
        const folder = SettingsProof.childUrl(parent, "linked-naming");
        const path = SettingsProof.localPath(folder);
        const formerName = p.name;
        const settlements = [];
        const settled = (operation, state, why) => settlements.push([operation, state, why]);
        const questions = [];
        let answerImmediately = false;
        const asked = (request, bytes, files, large, linked) => {
            questions.push({request, bytes, files, large, linked, operation: Session.untitledOperationId});
            if (answerImmediately)
                Session.answerSaveData(request, "linked");
        };
        Session.saveSettled.connect(settled);
        Session.saveDataChoiceNeeded.connect(asked);
        try {
            const cancelled = Session.beginUntitled("save");
            verify(Session.acceptUntitled(cancelled, "linked-naming", "", path, "", "", false),
                   "First Save accepts a form for the linked-data question");
            compare(questions.length, 1, "The owning Save asks exactly one linked-data question");
            verify(questions[0].linked && questions[0].operation === cancelled,
                   "The question belongs to the original linked operation");
            verify(Session.project === p && p.name === formerName && Session.untitled,
                   "The question leaves the open project untitled");
            Session.answerSaveData(questions[0].request, "cancel");
            compare(settlements, [[cancelled, "rejected", ""]], "Cancelling the question rejects its operation once");
            verify(!SettingsProof.fileObservation(folder, "project.edi").exists,
                   "Cancelling the question leaves the destination unwritten");

            const stale = Session.beginUntitled("save");
            verify(Session.acceptUntitled(stale, "linked-naming", "", path, "", "", false),
                   "Retry installs its own data question");
            compare(questions.length, 2, "Retry reaches a distinct data question");
            const current = Session.beginUntitled("manual-create");
            const error = Session.lastError;
            Session.answerSaveData(questions[1].request, "copy");
            compare(Session.untitledOperationId, current, "The obsolete data answer leaves the successor asking");
            compare(Session.lastError, error, "The obsolete data answer leaves the successor's error state alone");
            verify(!SettingsProof.fileObservation(folder, "project.edi").exists,
                   "An obsolete data answer cannot create a project");
            const occupied = SettingsProof.childUrl(parent, "late-occupant");
            verify(Session.acceptUntitled(current, "late-occupant", "", SettingsProof.localPath(occupied), "", "", false),
                   "A new destination can still be empty when the naming operation asks about its data");
            compare(questions.length, 3, "The pending destination reaches its real linked-data question");
            const occupant = "Another process owns these files";
            verify(SettingsProof.write(parent, "late-occupant/sentinel.txt", occupant),
                   "A separate writer occupies the previously empty destination while the question is open");
            Session.answerSaveData(questions[2].request, "linked");
            const refusal = Session.lastError;
            verify(refusal.length > 0, "The late occupant refusal explains why the save failed");
            compare(settlements, [[cancelled, "rejected", ""], [stale, "superseded", ""], [current, "refused", refusal]],
                    "The attempted write refuses the late occupant and settles its own operation once");
            compare(SettingsProof.text(occupied, "sentinel.txt"), occupant, "The refusal preserves the new occupant");
            verify(!SettingsProof.fileObservation(occupied, "project.edi").exists,
                   "The refusal publishes no project over the late occupant");
            verify(Session.project === p && Session.untitled && p.name === formerName,
                   "The refused write leaves the original project and name intact");

            const retry = Session.beginUntitled("save");
            answerImmediately = true;
            verify(Session.acceptUntitled(retry, "linked-naming", "", path, "", "", false),
                   "A synchronous Link answer completes the owning naming request, error: " + Session.lastError);
            compare(questions.length, 4, "The succeeded naming has a single linked-data question of its own");
            compare(settlements, [[cancelled, "rejected", ""], [stale, "superseded", ""], [current, "refused", refusal], [retry, "saved", ""]],
                    "A reentrant Link answer leaves exactly one terminal result for each operation");
            verify(SettingsProof.fileObservation(folder, "project.edi").exists,
                   "The reentrant Link answer writes a complete named project");
        } finally {
            Session.saveDataChoiceNeeded.disconnect(asked);
            Session.saveSettled.disconnect(settled);
        }
    }
    function test_d_quit_cancel_and_discard() {
        const p = work();
        app.close();
        const question = findChild(app, "unsavedChanges");
        tryCompare(question, "opened", true, 2000, "Quitting with untitled edits asks the ordinary unsaved-work question");
        for (const button of [Dialog.Save, Dialog.Discard, Dialog.Cancel])
            verify(question.standardButton(button), "Untitled work retains Save, Discard and Cancel choices");
        press(question.standardButton(Dialog.Cancel));
        tryCompare(question, "visible", false, 2000, "Cancel closes the unsaved-work question");
        verify(app.visible && Session.project === p && p.modified, "Cancel leaves the window and untitled work intact");
        app.close();
        tryCompare(question, "opened", true, 2000, "A second quit still protects the unchanged dirty work");
        press(question.standardButton(Dialog.Discard));
        tryCompare(app, "visible", false, 2000, "Explicit Discard permits the ordinary window close");
    }
    function test_d2_quit_save_names_and_closes() {
        work();
        app.close();
        const question = findChild(app, "unsavedChanges");
        tryCompare(question, "opened", true, 2000, "Quit with untitled edits offers its ordinary Save choice");
        press(question.standardButton(Dialog.Save));
        const dialog = creation(), folder = fill(dialog);
        const id = Session.untitledOperationId;
        verify(id > 0, "The Quit guard starts a naming operation");
        compare(dialog.untitledId, id, "Quit's Save names the work through the same Create form");
        const settlements = [];
        const settled = (operation, state, why) => settlements.push([
            operation, state, why, app.visible, SettingsProof.fileObservation(folder, "project.edi").exists
        ]);
        Session.saveSettled.connect(settled);
        try {
            press(dialog.standardButton(Dialog.Ok));
            tryCompare(app, "visible", false, 5000, "The original Quit resumes automatically after naming saves");
            compare(settlements, [[id, "saved", "", true, true]], "The project settles once before its owning Quit closes");
        } finally {
            Session.saveSettled.disconnect(settled);
        }
        verify(SettingsProof.fileObservation(folder, "project.edi").exists, "Quit's Save writes the chosen project folder");
        verify(Session.openProject(folder), "The project saved while quitting reopens normally");
        compare(Session.project.currentStructure.cell.lengthA.value, 7.125, "Quit's Save preserves the nontrivial untitled scientific edit");
    }
    function saveFixture(report = false) {
        const source = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"));
        if (report) {
            const p = draft();
            verify(p.createStructure() && p.createExperiment(), "First Save report has a real structure and experiment");
        } else {
            verify(Session.openProject(source), "The save starts with an existing on-disk project");
            tryCompare(Session.project, "calculating", false, 5000, "The original project is ready for measured data");
        }
        const data = SettingsProof.emptyDirectory();
        verify(SettingsProof.write(data, "measured.dat", Probe.readFile(SettingsProof.localPath(linkedInput))),
               "The save fixture has its own external measured file");
        loadLinked(Session.project, SettingsProof.childUrl(data, "measured.dat"));
        return source;
    }
    function menuChoice(menu, entry, copy = false) {
        Ui.expandGroup(test, Probe, app, "group.getStarted");
        Ui.click(test, Probe, app, "project." + menu);
        tryCompare(findChild(app, "project." + menu + ".menu"), "opened", true, 2000, "The actual Project menu opens");
        if (copy)
            press(Ui.find(Ui.windowRoot(app), "project.saveAs.copy"));
        const item = Ui.find(Ui.windowRoot(app), "project." + menu + "." + entry);
        verify(item, "The real Project menu exposes the requested entry: " + entry);
        press(item);
    }
    function saveAsRoute(route) {
        if (route === "shortcut") {
            const shortcuts = Probe.objectsWithProperty(app, "sequences").filter(item =>
                item.enabled && Array.from(item.sequences).some(sequence => String(sequence) === "Ctrl+Shift+S"));
            compare(shortcuts.length, 1, "The project window declares one enabled Save as shortcut");
            shortcuts[0].activated();
        } else if (route === "report") {
            Ui.click(test, Probe, app, "appBar.tab.report");
            const pane = Ui.selectSidebarTab(test, Ui.page(app), "basic");
            const group = findChild(pane, "group.reportExport");
            verify(group, "Report Main exposes the actual Export group");
            if (group.collapsed)
                press(group.titleArea);
            tryCompare(group, "collapsed", false, 2000, "The actual Export group opens before saving");
            const report = Session.project.report;
            report.writesHtml = true;
            report.writesPdf = false;
            report.writesCif = false;
            const button = findChild(group, "report.save");
            verify(button, "The expanded Export group owns Save report");
            tryVerify(() => {
                Ui.scrollIntoView(button);
                return button.enabled && Ui.exposed(button);
            }, 2000, "The HTML-only Save report button reaches the visible viewport");
            press(button);
        } else {
            menuChoice("saveAs", route === "copy" ? "folder" : route, route === "copy");
        }
    }
    function nextTurn() {
        let processed = false;
        Qt.callLater(() => processed = true);
        tryVerify(() => processed, 2000, "The queued save continuation reaches the next event-loop turn");
    }
    function acceptSavePicker(target, allowFormat = false) {
        const format = findChild(app, "saveAs.choice");
        let dialogs;
        tryVerify(() => {
            dialogs = SettingsProof.projectFileDialogs(app, false);
            return dialogs.length === 1 || (allowFormat && format.opened);
        }, 2000, "Save as offers the destination through the real picker");
        if (dialogs.length === 0)
            press(format.standardButton(Dialog.Ok));
        tryVerify(() => {
            dialogs = SettingsProof.projectFileDialogs(app, false);
            return dialogs.length === 1;
        }, 2000, "The selected format reaches one native destination picker");
        const chooser = dialogs[0];
        chooser.selectedFile = target;
        compare(String(chooser.selectedFile), String(target), "The native picker retains the chosen path");
        chooser.done(Dialog.Accepted);
        tryCompare(chooser, "visible", false, 2000, "Qt dismisses the picker when it delivers the chosen path");
    }
    function test_g_save_as_policy_data() {
        const rows = [];
        for (const route of ["folder", "zip", "h5", "copy", "shortcut", "report"])
            for (const policy of ["ask", "all", "linked"])
                rows.push({tag: route + "-" + policy, route, policy, cancel: false});
        rows.push({tag: "report-ask-cancelled", route: "report", policy: "ask", cancel: true});
        return rows;
    }
    function test_g_save_as_policy(data) {
        saveFixture(data.route === "report");
        const p = Session.project;
        p.includeDataOnSave = data.policy;
        const parent = SettingsProof.emptyDirectory();
        const archive = data.route === "zip" || data.route === "h5";
        const name = archive ? "saved." + data.route : "saved";
        const target = SettingsProof.childUrl(parent, name);
        const written = () => SettingsProof.fileObservation(parent, archive ? name : name + "/project.edi").exists === true;
        const ends = [];
        const questions = [];
        const settled = (id, state, why) => ends.push([id, state, why, written()]);
        const asked = (request, bytes, files, large, linked) => questions.push([linked, large]);
        Session.saveSettled.connect(settled);
        Session.saveDataChoiceNeeded.connect(asked);
        try {
            saveAsRoute(data.route);
            acceptSavePicker(target);
            const saved = data.policy !== "ask" || (!data.cancel && ["folder", "report"].includes(data.route));
            if (data.policy === "ask") {
                const choice = findChild(app, "save.dataChoice");
                tryCompare(choice, "opened", true, 2000, "Ask presents the linked-data decision after the picker");
                compare(questions, [[true, false]], "Small linked data cause one policy question");
                compare(ends, [], "The picker or policy question cannot settle the save");
                verify(!written(), "The requested destination stays unwritten while the question is open");
                if (saved) {
                    const request = choice.request;
                    choice.close();
                    Session.answerSaveData(request, "linked");
                } else {
                    choice.reject();
                }
                tryVerify(() => ends.length > 0, 5000, "Answering the linked-data question settles the save");
            } else {
                tryVerify(() => ends.length > 0, 5000, "An explicit policy completes the direct save");
                compare(questions, [], "Include all and Keep linked need no question for small data");
            }
            nextTurn();
            verify(ends[0][0] > 0, "The save has a positive operation identity");
            compare(ends, [[ends[0][0], saved ? "saved" : "rejected", "", saved]],
                    "The save settles once, with its terminal state and matching destination write");
            if (data.route === "report") {
                if (saved)
                    tryVerify(() => p.report.savedReports.some(row => row.format === "html" && row.state === "current"),
                              5000, "Save report resumes after its project has been saved");
                else
                    compare(p.report.savedReports.length, 0, "The cancelled save produces no report");
            }
        } finally {
            Session.saveDataChoiceNeeded.disconnect(asked);
            Session.saveSettled.disconnect(settled);
        }
    }
    function guardSave(action) {
        if (action === "quit")
            app.close();
        else if (action === "open")
            menuChoice("load", "folder");
        else
            Ui.click(test, Probe, app, "appBar.button.reset");
        const guard = findChild(app, "unsavedChanges");
        tryCompare(guard, "opened", true, 2000, "The actual replacement or Quit sees unsaved edits");
        press(guard.standardButton(Dialog.Save));
    }
    function finishGuardAction(action, project, chooser) {
        if (action === "quit")
            tryCompare(app, "visible", false, 5000, "Quit resumes after saving");
        else if (action === "close")
            tryVerify(() => Session.project !== project, 5000, "Close retires the saved project");
        else {
            tryCompare(chooser, "visible", true, 5000, "Open reaches its picker after saving");
            const successor = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/report_evolution/project"));
            verify(SettingsProof.chooseProjectLocation(chooser, successor, true), "The resumed Open accepts another project");
            tryVerify(() => Session.project && Session.project !== project, 5000, "Open publishes its selected replacement");
        }
    }
    function test_h_guard_waits_for_save_data() {
        const rows = [];
        for (const action of ["close", "quit", "open"])
            for (const outcome of ["saved", "rejected", "refused", "superseded"])
                rows.push({tag: action + "-" + outcome, action, outcome});
        return rows;
    }
    function test_h_guard_waits_for_save(data) {
        const source = saveFixture();
        const p = Session.project;
        const title = "Guarded write of 7.125";
        p.title = title;
        p.includeDataOnSave = "ask";
        const chooser = findChild(app, "project.openFolderChooser");
        const actionPending = () => app.visible && Session.project === p && !chooser.visible;
        const savedBytes = () => {
            const record = SettingsProof.fileObservation(source, "project.edi");
            return record.exists === true && record.text.includes(title);
        };
        const ends = [];
        const settled = (id, state, why) => ends.push({id, state, why, pending: actionPending(), written: savedBytes()});
        Session.saveSettled.connect(settled);
        try {
            guardSave(data.action);
            const choice = findChild(app, "save.dataChoice");
            tryCompare(choice, "opened", true, 2000, "The guard's Save reaches a linked-data decision");
            verify(actionPending() && !savedBytes(), "The waiting action and publication are both held during the question");
            compare(ends, [], "A guard Save remains unsettled until its decision is answered");

            if (data.outcome === "saved") {
                choice.close();
                Session.answerSaveData(choice.request, "linked");
                finishGuardAction(data.action, p, chooser);
            } else if (data.outcome === "rejected") {
                choice.reject();
            } else if (data.outcome === "refused") {
                verify(SettingsProof.remove(source, "project.edi") &&
                       SettingsProof.write(source, "project.edi/occupant", "directory owned by another writer"),
                       "A directory occupies the project-record path while Save is waiting");
                p.includeDataOnSave = "linked";
                choice.close();
                Session.answerSaveData(choice.request, "linked");
            } else {
                const oldQuestion = choice.request;
                choice.close();
                p.includeDataOnSave = "linked";
                verify(Session.saveProjectAs(SettingsProof.emptyDirectory(), false, true), "A separate saved copy takes over from the waiting Save");
                Session.answerSaveData(oldQuestion, "copy");
            }
            const distinctSaves = data.outcome === "superseded" ? 2 : 1;
            tryVerify(() => ends.length >= distinctSaves, 5000, "The save reports its end even if publication must replan");
            nextTurn();
            compare(ends.length, distinctSaves, "Every started save has exactly one terminal notification");
            const first = ends[0];
            verify(first.id > 0, "The guard's save carries a positive operation identity");
            compare(first.state, data.outcome, "The guard observes the terminal state of its own save");
            compare(first.pending, true, "The guarded action has not run at the save notification");
            compare(first.written, data.outcome === "saved", "Only saved observes the new bytes in the original project");
            compare(first.why.length > 0, data.outcome === "refused", "Only the delayed refusal carries a reason");
            if (data.outcome === "superseded")
                verify(ends[1].id > 0 && ends[1].id !== first.id && ends[1].state === "saved",
                       "The later successful copy settles under a different id");
            if (data.outcome !== "saved")
                verify(actionPending() && p.modified && !savedBytes(),
                       "A rejected, refused or superseded save drops the waiting action and keeps its unsaved edit");
        } finally {
            Session.saveSettled.disconnect(settled);
        }
    }
    function test_i_guard_waits_for_destination_data() {
        return ["close", "quit", "open"].map(action => ({tag: action, action}));
    }
    function test_i_guard_waits_for_destination(data) {
        const original = SettingsProof.copyProjectArchive(
            Probe.repoUrl("tests/fixtures/project_archive/sc-neut-cwl_tb2ti2o7-heidi_basic.zip"), true);
        verify(!SettingsProof.archiveLocationWritable(original), "The test archive requires a new writable destination");
        const originalBytes = SettingsProof.projectArchiveBytes(original);
        verify(originalBytes.length > 0 && Session.openProject(original), "A real named project opens from the read-only archive");
        const p = Session.project;
        verify(!Session.untitled && Session.needsSaveAs, "This guard must find a destination for an already named project");
        tryCompare(p, "calculating", false, 5000, "The archived project is ready for an unsaved edit");
        p.title = "Edits from the read-only original";

        const chooser = findChild(app, "project.openFolderChooser");
        const pending = () => app.visible && Session.project === p && !chooser.visible;
        const target = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "saved-copy");
        const written = () => {
            const record = SettingsProof.fileObservation(target, "project.edi");
            return record.exists === true && record.text.includes("Edits from the read-only original");
        };
        const ends = [];
        const settled = (id, state, why) => ends.push([id, state, why, pending(), written()]);
        Session.saveSettled.connect(settled);
        try {
            guardSave(data.action);
            verify(pending() && !written(), "The guarded action waits while choosing its first writable destination");
            compare(ends, [], "Finding a writable destination does not settle the guard Save");
            acceptSavePicker(target, true);
            tryVerify(() => ends.length > 0, 5000, "The destination write reports a terminal save result");
            verify(ends[0][0] > 0, "The guarded Save as has an operation identity");
            compare(ends, [[ends[0][0], "saved", "", true, true]],
                    "The first writable destination contains the edit before the guarded action runs");
            compare(SettingsProof.projectArchiveBytes(original), originalBytes, "Guarded Save as retains every byte of the original archive");
            finishGuardAction(data.action, p, chooser);
            compare(ends.length, 1, "The resumed action does not settle the save again");
        } finally {
            Session.saveSettled.disconnect(settled);
        }
    }
    function test_e_dialog_labels() {
        Ui.expandGroup(test, Probe, app, "group.getStarted");
        Ui.click(test, Probe, app, "project.create");
        const dialog = creation();
        const labels = Render.descendants(dialog.contentItem).filter(item => typeof item.text === "string").map(item => item.text);
        for (const title of ["Short name · Folder", "Title", "Authors", "Description", "Location"])
            verify(labels.includes(title), "Create names the field by its actual purpose: " + title);
        verify(!labels.some(label => /directory/i.test(label)), "Project creation uses Folder rather than Directory");
    }
    function test_f_dialog_hints_data() {
        return [
            {
                tag: "name",
                purpose: "folder"
            },
            {
                tag: "title",
                purpose: "report"
            },
            {
                tag: "authors",
                purpose: "report"
            },
            {
                tag: "description",
                purpose: "report"
            },
            {
                tag: "location",
                purpose: "folder"
            }
        ].sort((a, b) => a.tag < b.tag ? -1 : 1);
    }
    function test_f_dialog_hints(data) {
        Ui.expandGroup(test, Probe, app, "group.getStarted");
        Ui.click(test, Probe, app, "project.create");
        const dialog = creation(), field = findChild(dialog, "createProject." + data.tag);
        verify(field !== null, "The create form exposes its " + data.tag + " field");
        const hint = String(field.placeholderText || "");
        verify(new RegExp(data.purpose, "i").test(hint), "The " + data.tag + " placeholder explains its actual " + data.purpose + " use");
        verify(!/directory/i.test(hint), "The create placeholder calls its destination a Folder");
        if (data.tag === "authors")
            verify(/;/.test(hint), "The Authors placeholder explains semicolon separation");
    }
}
