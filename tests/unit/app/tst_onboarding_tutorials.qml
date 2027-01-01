// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import ReportAcceptance 1.0
import QtTest
import edi.app
import EdiAcceptance 1.0
import OnboardingAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

TestCase {
    id: test
    name: "OnboardingTutorials"
    when: windowShown
    property var app
    property var panel
    property var chooser
    property var launchButton
    SignalSpy {
        id: clickedSpy
        signalName: "clicked"
    }
    Component {
        id: application
        Main {}
    }
    function init() {
        Session.closeProject();
        app = application.createObject(null);
        verify(app !== null, "Tutorial acceptance opens the production window");
        app.width = 1200;
        app.height = 800;
        AppState.open(AppState.Page.Home);
        verify(waitForRendering(app.contentItem), "Tutorial input starts on the rendered Home page");
        const named = Probe.objectsWithProperty(app, "objectName");
        const panels = named.filter(item => item.objectName === "tutorialPanel");
        const choosers = named.filter(item => item.objectName === "tutorials");
        compare(panels.length, 1, "The window owns exactly one written tutorial panel");
        compare(choosers.length, 1, "The window owns exactly one Tutorials chooser");
        panel = panels[0];
        chooser = choosers[0];
        const buttons = Probe.objectsWithProperty(app, "text").filter(item => item.visible && item.text === "Tutorials" && typeof item.clicked === "function");
        compare(buttons.length, 1, "Home exposes the actual Tutorials action");
        launchButton = buttons[0];
    }
    function cleanup() {
        if (app && panel && panel.visible)
            panel.stop();
        clickedSpy.target = null;
        Session.closeProject();
        if (app)
            app.destroy();
        app = null;
        panel = null;
        chooser = null;
        launchButton = null;
    }
    function control(name) {
        if (name === "tutorial")
            return panel;
        if (name === "tutorials")
            return chooser;
        const root = name.startsWith("tutorial.") ? panel : chooser;
        const owned = Probe.objectsWithProperty(root, "objectName");
        const visual = Render.descendants(root.contentItem || root);
        const matches = owned.concat(visual.filter(item => !owned.includes(item))).filter(item => item.objectName === name);
        compare(matches.length, 1, "The tutorial exposes its actual control " + name);
        return matches[0];
    }
    // While a card is on its way the app takes no press (edi ADR-0103), so the user's comes after it.
    function waitForCard(name) {
        tryVerify(() => {
            if (AppState.cardMoving) {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
            }
            return !AppState.cardMoving;
        }, 5000, "The change of the card ends before the user's press: " + name);
    }
    function activate(item, name, localLayout = false) {
        verify(item !== null && item !== undefined, "The tutorial action exists before input: " + name);
        tryVerify(() => item.visible && item.enabled && Ui.exposed(item), 2000,
            "The tutorial action is exposed and enabled before input: " + name);
        verify(waitForPolish(localLayout ? item : app, 2000), "The tutorial control and its required layout finish before input: " + name);
        app.update();
        verify(waitForRendering(app.contentItem, 2000), "The exposed action reaches a rendered frame before input: " + name);
        waitForCard(name);
        const point = Ui.clickPoint(item);
        verify(point !== null, "The tutorial input point remains inside the exposed control: " + name);
        clickedSpy.target = item;
        clickedSpy.clear();
        verify(clickedSpy.valid, "The actual tutorial button exposes its clicked signal: " + name);
        mouseClick(item, point.x, point.y);
        compare(clickedSpy.count, 1, "The actual tutorial action is activated exactly once: " + name);
    }
    function clickControl(name) {
        activate(control(name), name);
    }
    function introButton(label) {
        const name = "tutorial." + label.toLowerCase();
        return Render.descendants(panel.contentItem).find(item =>
            item.objectName === name && typeof item.clicked === "function" && Ui.exposed(item));
    }

    function tutorialRow(id) {
        const table = control("tutorials.list");
        const index = Probe.rows(chooser.catalogue).findIndex(row => row.exampleId === id);
        verify(index >= 0, "The requested lesson belongs to the actual Tutorials catalogue: " + id);
        table.positionViewAtIndex(index, ListView.Contain);
        let row;
        tryVerify(() => {
            OnboardingProbe.incubate(app);
            row = table.itemAtIndex(index);
            return row && row.objectName === "tutorials.row." + id && Ui.exposed(row);
        }, 4000, "The current list creates and shows the delegate of the chosen lesson: " + id);
        return row;
    }
    function showTutorialButton(id) {
        const row = tutorialRow(id);
        const table = control("tutorials.list");
        function fullyVisible() {
            const y = row.mapToItem(table, 0, 0).y;
            return y >= -1 && y + row.height <= table.height + 1;
        }
        tryVerify(() => {
            if (fullyVisible())
                return true;
            if (!table.moving) {
                const direction = row.mapToItem(table, 0, 0).y < -1 ? 360 : -360;
                mouseWheel(table, table.width / 2, table.height / 2, 0, direction);
            }
            return false;
        }, 3000, "Real wheel input exposes the full tutorial row for " + id);
        return control("tutorials.open." + id);
    }
    function openIntroduction(id) {
        activate(showTutorialButton(id), "Tutorial row " + id);
        tryCompare(control("tutorials"), "visible", false, 2000, "The Tutorials chooser closes before the written-step controls receive input");
        tryCompare(control("tutorial"), "opened", true, 2000, "The written tutorial panel finishes opening before its steps are used");
        tryVerify(() => introButton("Start") !== undefined && introButton("Close") !== undefined,
                  2000, "Every tutorial starts with its Start and Close introduction controls");
    }

    function startTutorial(id) {
        const original = Session.project;
        openIntroduction(id);
        activate(introButton("Start"), "Start the tutorial from its introduction");
        const steps = tutorialEntries().find(entry => entry.id === id).steps;
        tryVerify(() => {
            OnboardingProbe.advanceClock(20);
            OnboardingProbe.incubate(app);
            return panel.underway && panel.shownStep === panel.firstStep && panel.shown?.target === steps[0].target && !panel.settling;
        }, 10000, "Start shows the actual first card after tutorial entry settles: " + id);
        verify(Session.hasProjectSetAside, "Starting the tutorial holds the user's own project apart");
        if (id !== "interface") {
            compare(Session.project, null, "Scientific tutorials wait for the learner to create a project");
            const createStep = steps.findIndex(step => step.target === "project.create");
            verify(createStep >= 0, "A scientific tutorial begins with the user's Create project action");
            compare(app.appBarCentralTabs.currentIndex, AppState.Page.Home, "The scientific lesson begins at Home Start");
            Ui.click(test, Probe, app, "home.start");
            tryVerify(() => {
                OnboardingProbe.advanceClock(20);
                OnboardingProbe.incubate(app);
                return panel.shownStep === panel.firstStep + createStep && panel.shown?.target === "project.create" && !panel.settling;
            }, 10000, "The learner's Start action advances to the rendered Project creation card");
            Ui.expandGroup(test, Probe, app, "group.getStarted");
            Ui.click(test, Probe, app, "project.create");
            const dialog = SettingsProof.creationDialog(app);
            verify(dialog !== null, "The ownership witness uses the real Create project form");
            tryCompare(dialog, "opened", true, 2000, "The creation form opens before the learner enters its name");
            dialog.projectParentDirectory = String(SettingsProof.emptyDirectory());
            const field = findChild(dialog, "createProject.name");
            const name = "owned_" + id.replace(/[^\w]/g, "_");
            verify(field !== null, "The real Create form has a project-name field");
            mouseClick(field, field.width / 2, field.height / 2);
            tryCompare(field, "activeFocus", true, 2000, "The real Name field receives focus before typing");
            verify(SettingsProof.type(field, name), "The ownership witness supplies a real learner-entered project name");
            activate(dialog.standardButton(Dialog.Ok), "Create learner project");
            tryVerify(() => Session.project !== null && Session.project.name === name, 3000, "The learner's project exists before its ownership is exercised");
        } else {
            tryVerify(() => Session.project !== null && Session.project !== original && panel.temporary &&
                !Session.openingExample && !Session.project.calculating, 8000,
                "The example finishes opening into a separate project before the ownership check");
        }
    }
    function nextStep(index, total) {
        clickControl("tutorial.next");
        tryCompare(control("tutorial.progress"), "text", "Step " + (index + 1) + " of " + total, 2000, "Next advances to the requested written step before another action");
    }
    function tutorialEntries() {
        const entries = JSON.parse(OnboardingProbe.sourceText("app/tutorials/manifest.json")).tutorials;
        for (const entry of entries) {
            if (!entry.steps && entry.tour) {
                const pages = JSON.parse(OnboardingProbe.sourceText("app/tutorials/" + entry.tour)).pages;
                entry.steps = pages.reduce((steps, page) => steps.concat(page.steps.map(step => Object.assign({
                            page: page.page
                        }, step))), []);
            }
        }
        return entries;
    }
    function tutorials() {
        activate(launchButton, "Home Tutorials");
        tryCompare(control("tutorials"), "opened", true, 2000, "The Tutorials chooser finishes opening before a script is selected");
        const entries = tutorialEntries();
        const expected = JSON.parse(OnboardingProbe.sourceText("tests/fixtures/tutorial_cases/app-tutorials.json")).required;
        const available = expected.filter(id => ApplicationInfo.assistantBuilt || !id.startsWith("lesson-7."));
        compare(entries.map(entry => entry.id).sort().join(","), expected.slice().sort().join(","), "The manifest has the three tours and numbered lessons");
        compare(Probe.rows(chooser.catalogue).map(row => row.exampleId).sort().join(","), available.slice().sort().join(","), "The live dialog has exactly the available tours and lessons");
        return entries.filter(entry => available.includes(entry.id));
    }
    function test_each_tutorial_begins_with_the_shared_introduction() {
        const entries = tutorials();
        // These lessons ask the learner to create an empty project before opening any example.
        const newProjectLessons = ["lesson-2.1", "lesson-2.2", "lesson-3.2",
                                   "lesson-3.17", "lesson-5.2", "lesson-5.3"];
        for (const entry of entries) {
            const original = Session.project;
            openIntroduction(entry.id);
            verify(panel.shown && !panel.shown.target && !panel.shown.check,
                   "The introduction has neither a page target nor an action check");
            compare(Session.project, original, "Showing the introduction leaves the user's project untouched");
            const copy = control("tutorial.text").text;
            const expected = entry.id === "tour-preferences" ? /opens no project/i :
                newProjectLessons.includes(entry.id) ? /new, empty project/i : /project of its own, opened beside yours/i;
            verify(expected.test(copy), "The introduction explains the project mode for " + entry.id);
            activate(introButton("Start"), "Start the selected tutorial");
            tryVerify(() => panel.shown && panel.shown.target === entry.steps[0].target,
                      3000, "Start reaches that tutorial's original first step");
            panel.stop();
            tryCompare(panel, "visible", false, 3000, "Stopping returns to the tutorial chooser");
            tutorials();
        }
    }

    function test_close_and_escape_leave_the_intro_available_on_reentry() {
        const id = "interface";
        tutorials();
        openIntroduction(id);
        activate(introButton("Close"), "Close the introduction before any tutorial work starts");
        tryCompare(panel, "visible", false, 2000, "Close dismisses the introduction");
        tutorials();
        openIntroduction(id);
        keyClick(Qt.Key_Escape);
        tryCompare(panel, "visible", false, 2000, "Escape dismisses the introduction");
        compare(Session.project, null, "Closing the introduction does not create a project");
        tutorials();
        openIntroduction(id);
        verify(introButton("Start"), "Starting again offers the introduction each time");
    }

    function test_popup_lists_the_shared_scripts() {
        const entries = tutorials();
        const table = control("tutorials.list");
        const ids = Probe.rows(chooser.catalogue).map(row => row.exampleId);
        compare(table.count, entries.length, "The Tutorials list presents the whole verified catalogue");
        for (const entry of entries) {
            const index = ids.indexOf(entry.id), name = "tutorials.row." + entry.id;
            // Opening the popup finishes before the offscreen delegate cache is complete.
            table.positionViewAtIndex(index, ListView.Contain);
            let row;
            tryVerify(() => {
                row = table.itemAtIndex(index);
                return row && row.objectName === name && row.enabled && Ui.exposed(row);
            }, 2000, "The requested tutorial gets its own visible, enabled row in the viewport: " + entry.id);
            compare(control(name), row, "The single named tutorial control belongs to the expected model row");
            verify(Probe.objectsWithProperty(row, "text").some(item => item.text === entry.title) || row.text === entry.title, "The popup displays the title from the script it opens");
        }
    }
    function test_scientific_tutorial_does_not_modify_the_user_project_data() {
        return [
            {
                tag: "lesson-2.1",
                id: "lesson-2.1"
            },
            {
                tag: "lesson-3.2",
                id: "lesson-3.2"
            }
        ];
    }
    function test_scientific_tutorial_does_not_modify_the_user_project(data) {
        retainedProject();
        const original = Session.project;
        original.description = "unsaved user description retained through tutorial";
        tutorials();
        startTutorial(data.id);
        verify(Session.project !== null && Session.project !== original, "The learner creates a separate temporary project after entering the scientific tutorial");
        compare(original.description, "unsaved user description retained through tutorial", "Starting a tutorial preserves unsaved edits on the user's own project");
        clickControl("tutorial.stop");
        tryCompare(control("tutorial"), "visible", false, 2000, "Stopping closes the written tutorial panel");
        compare(Session.project, original, "Stopping the written tutorial restores the exact user's project object");
        compare(Session.project.description, "unsaved user description retained through tutorial", "Stopping a tutorial preserves the user's unsaved edits");
    }
    function test_script_completion_offers_keep_and_discard_data() {
        return [
            {
                tag: "keep",
                keep: true
            },
            {
                tag: "discard",
                keep: false
            }
        ];
    }
    function test_script_completion_offers_keep_and_discard(data) {
        retainedProject();
        const original = Session.project;
        const entries = tutorials();
        const entry = entries.find(item => item.id === "lesson-2.1");
        startTutorial("lesson-2.1");
        const temporary = Session.project;
        verify(temporary !== null && temporary !== original, "Completion choices refer to the tutorial's temporary project");
        // Scientific progression has its own actor; this case exercises the real
        // completion actions after the learner has created the owned project.
        panel.step = panel.firstStep + entry.steps.length - 1;
        panel.show();
        tryCompare(control("tutorial"), "atEnd", true, 2000, "The completion choices replace Next only at the final written step");
        waitForCard("tutorial.keep");
        const keep = control("tutorial.keep"), discard = control("tutorial.discard");
        compare(keep.ToolTip.text, "Keep working in this project", "The keep icon explains its action");
        compare(discard.ToolTip.text, "Close the tutorial and its project", "The close icon explains its action");
        verify(control("tutorial.end").text.includes("return to yours"), "The final callout explains that closing restores the user's prior project");
        activate(data.keep ? keep : discard, data.keep ? "tutorial.keep" : "tutorial.discard");
        tryCompare(control("tutorial"), "visible", false, 2000, "The chosen completion action closes the written tutorial panel");
        compare(Session.project, data.keep ? temporary : original, "Keep retains the tutorial project and Discard restores the user's project");
    }
    function clickApp(name) {
        tryVerify(() => app.pagesBuilt === app.pagesWanted, 5000, "Workflow pages finish loading before the next tutorial accident input");
        tryVerify(() => Ui.control(Probe, app, name) !== null, 2000, "The requested app action is present before tutorial input: " + name);
        const item = Ui.control(Probe, app, name);
        activate(item, name, true);
        if (name.includes(".tab.")) {
            tryCompare(item, "checked", true, 2000, "The actual tutorial accident input selects its requested tab: " + name);
            if (name.startsWith("appBar.tab."))
                Ui.waitForWorkflowPage(test, app, () => OnboardingProbe.incubate(app));
            tryVerify(() => !Ui.moving(app.contentItem), 2000,
                "The selected page finishes moving before the next tutorial action: " + name);
        }
    }
    function retainedProject() {
        verify(Session.openProject(SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"))), "Tutorial accidents start with a real user's saved project");
        tryCompare(Session.project, "calculating", false, 5000, "The user's actual project finishes loading");
    }
    function userProject() {
        retainedProject();
        Session.project.description = "user edit awaiting save before Tutorials";
        OnboardingProbe.rememberProject(Session.project);
        return {
            path: Session.project.path,
            location: Session.projectLocation,
            needsSaveAs: Session.needsSaveAs
        };
    }
    function rememberedIntact(before) {
        verify(OnboardingProbe.rememberedAlive(), "No tutorial action deletes the user's original project before consent");
        compare(OnboardingProbe.rememberedProperty("description"), "user edit awaiting save before Tutorials", "The original user's unsaved description survives accidental actions");
        compare(OnboardingProbe.rememberedProperty("path"), before.path, "The user's backing folder is not moved by a tutorial");
        verify(OnboardingProbe.rememberedProperty("modified"), "The user's original project remains unsaved until its own save");
    }
    function returnedIntact(before) {
        rememberedIntact(before);
        verify(OnboardingProbe.isRemembered(Session.project), "Stopping returns the exact original user project");
        compare(Session.projectLocation, before.location, "Stopping retains the original save destination");
        compare(Session.needsSaveAs, before.needsSaveAs, "Stopping retains the original Save versus Save as behavior");
    }
    function named(name) {
        const matches = Probe.objectsWithProperty(app, "objectName").filter(item => item.objectName === name);
        compare(matches.length, 1, "The real application owns one requested dialog: " + name);
        return matches[0];
    }
    function test_home_reentry_cannot_replace_the_user_project_data() {
        const rows = [];
        for (const first of ["lesson-2.1", "lesson-3.2"])
            for (const second of ["lesson-2.1", "lesson-3.2", "interface"])
                rows.push({
                    tag: first + "-then-" + second,
                    first: first,
                    second: second
                });
        return rows;
    }
    function test_home_reentry_cannot_replace_the_user_project(data) {
        // Accident: the panel is nonmodal, so the user returns Home and picks another tutorial.
        const before = userProject();
        tutorials();
        startTutorial(data.first);
        clickApp("appBar.tab.home");
        tutorials();
        verify(waitForPolish(app), "A second tutorial selection finishes its actual page layout");
        const firstOwner = Session.project;
        const firstCard = panel.shownStep;
        const second = showTutorialButton(data.second);
        const point = Ui.clickPoint(second);
        verify(point !== null, "The disabled launch button is still physically exposed");
        const hit = second.mapToItem(app.contentItem, point.x, point.y);
        clickedSpy.target = second;
        verify(clickedSpy.valid, "Observe the actual second tutorial launch button");
        clickedSpy.clear();
        const enabledBeforeClick = second.enabled;
        mouseClick(app.contentItem, hit.x, hit.y);
        app.update();
        verify(waitForRendering(app.contentItem, 2000), "The window renders the outcome of the second pointer click");
        verify(!enabledBeforeClick && !second.enabled, "Every running tutorial disables another launch");
        compare(clickedSpy.count, 0, "The real click on the disabled row cannot activate it");
        compare(chooser.opened, true, "The refused pointer click leaves the original chooser open");
        compare(panel.tutorial.id, data.first, "The original tutorial still owns its panel");
        compare(panel.shownStep, firstCard, "The second click leaves the original card in place");
        compare(Session.project, firstOwner, "The second click keeps the first tutorial's project");

        const admittedAgain = data.second === "interface"
            ? Session.openExampleAside("pd-neut-cwl_lbco-hrpt") : Session.setProjectAside();
        compare(admittedAgain, false, "The Session refuses a second set-aside independently of the button");
        compare(Session.lastError, "a tutorial already holds a project aside");
        compare(Session.hasProjectSetAside, true, "The initial set-aside is still held by Session");
        compare(Session.project, firstOwner, "The refused Session request retains the active tutorial project");
        rememberedIntact(before);
        keyClick(Qt.Key_Escape);
        tryCompare(chooser, "visible", false, 2000, "Escape closes only the still-open chooser");
        clickControl("tutorial.stop");
        tryCompare(panel, "visible", false, 2000, "Stopping closes the original tutorial");
        returnedIntact(before);
    }
    function test_unsaved_set_aside_project_blocks_replacement_and_quit_data() {
        return [
            {
                tag: "quit",
                quit: true
            },
            {
                tag: "replace",
                quit: false
            }
        ];
    }
    function test_unsaved_set_aside_project_blocks_replacement_and_quit(data) {
        // Accident: Fitting is an unmodified example; Quit/Open checks only that active example.
        const before = userProject();
        tutorials();
        startTutorial("interface");
        verify(!Session.project.modified, "The accident reaches an unmodified tutorial over a modified user project");
        let ran = false;
        if (data.quit)
            app.close();
        else
            AppState.afterChanges(() => ran = true);
        const question = named("unsavedChanges");
        tryVerify(() => question.visible || ran || !app.visible, 2000, "The real quit or replacement reaches its guard or continuation");
        verify(app.visible && !ran && question.visible, "Quit and project replacement require consent for the unsaved set-aside user project");
        activate(question.standardButton(Dialog.Cancel), "Cancel unsaved user changes");
        rememberedIntact(before);
        clickControl("tutorial.stop");
        returnedIntact(before);
    }
    function test_pending_text_edit_survives_home_and_tutorial_entry() {
        // Accident: a user types in Project Text, then selects a tutorial without Apply.
        const before = userProject();
        clickApp("appBar.tab.project");
        clickApp("sideBar.tab.text");
        Preferences.textShow = "editable";
        tryVerify(() => Ui.control(Probe, app, "text.view") !== null, 2000, "The actual Project Text editor finishes loading before keyboard input");
        const editor = Ui.control(Probe, app, "text.view");
        tryCompare(editor, "readOnly", false, 2000, "The accident reaches the actual editable Project Text tab");
        editor.forceActiveFocus();
        keyClick(Qt.Key_End, Qt.ControlModifier);
        keyClick(Qt.Key_Return);
        for (const character of "# pending-text-edit-must-survive")
            keyClick(character, Qt.NoModifier, 0);
        keyClick(Qt.Key_Return);
        tryVerify(() => AppState.textEdit !== null, 2000, "Real keyboard input creates an unapplied Text-tab edit");
        const pending = AppState.textEdit;
        const text = editor.text;
        verify(text.includes("pending-text-edit-must-survive"), "The pending edit belongs to the real text editor");
        clickApp("appBar.tab.home");
        const prompts = Probe.objectsWithProperty(app, "objectName").filter(item => item.objectName === "text.discard" && item.visible);
        if (prompts.length) {
            activate(prompts[0].standardButton(Dialog.Cancel), "Cancel unapplied Text edit");
            compare(AppState.textEdit, pending, "Cancel retains the owner of the pending Text edit");
            compare(editor.text, text, "Cancel retains every byte typed before tutorial entry");
            returnedIntact(before);
            return;
        }
        tutorials();
        openIntroduction("lesson-3.2");
        verify(waitForPolish(app), "Tutorial entry finishes before pending edit ownership is inspected");
        verify(AppState.textEdit === pending && pending.dirty, "Tutorial entry cannot destroy or detach an unapplied Text edit without consent");
        compare(editor.text, text, "An unapplied Text edit survives tutorial entry byte for byte");
        rememberedIntact(before);
    }
}
