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
    }
    function cleanup() {
        if (app && panel && panel.visible)
            panel.stop();
        clickedSpy.target = null;
        OnboardingProbe.stopClock();
        Session.closeProject();
        if (app)
            app.destroy();
        app = null;
        panel = null;
        chooser = null;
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
    function activate(item, name, localLayout = false) {
        verify(item !== null && item !== undefined, "The tutorial action exists before input: " + name);
        tryVerify(() => item.visible && item.enabled && Ui.exposed(item), 2000, "The tutorial action is exposed and enabled before input: " + name);
        verify(waitForPolish(localLayout ? item : app), "The tutorial control and its required layout finish before input: " + name);
        app.update();
        const point = Ui.clickPoint(item);
        verify(point !== null, "The tutorial input point remains inside the exposed control: " + name);
        if (item.objectName.startsWith("tutorials.row.")) {
            mouseClick(item, point.x, point.y);
        } else {
            clickedSpy.target = item;
            clickedSpy.clear();
            verify(clickedSpy.valid, "The actual tutorial button exposes its clicked signal: " + name);
            mouseClick(item, point.x, point.y);
            compare(clickedSpy.count, 1, "The actual tutorial action is activated exactly once: " + name);
        }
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
        const index = Probe.rows(chooser.catalogue).findIndex(item => item.exampleId === id);
        verify(index >= 0, "The selected lesson belongs to the tutorial catalogue");
        table.positionViewAtIndex(index, ListView.Contain);
        let row;
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            row = table.itemAtIndex(index);
            return row && row.objectName === "tutorials.row." + id && Ui.exposed(row);
        }, 2000, "The selected tutorial is rendered before its row receives input");
        return row;
    }

    function openIntroduction(id) {
        activate(tutorialRow(id), "Tutorial row " + id);
        tryCompare(control("tutorials"), "visible", false, 2000, "The Tutorials chooser closes before the written-step controls receive input");
        tryCompare(control("tutorial"), "opened", true, 2000, "The written tutorial panel finishes opening before its steps are used");
        tryVerify(() => introButton("Start") !== undefined && introButton("Close") !== undefined,
                  2000, "Every tutorial starts with its Start and Close introduction controls");
    }

    function startTutorial(id) {
        openIntroduction(id);
        OnboardingProbe.startClock();
        activate(introButton("Start"), "Start the tutorial from its introduction");
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            return panel.underway && panel.shownStep === panel.firstStep &&
                   !panel.settling && panel.opacity === 1;
        }, 5000, "Start reaches the first settled authored card before the next press");
        if (id === "interface") {
            tryVerify(() => Session.hasProjectSetAside && Session.project && !Session.project.modified,
                      5000, "The Interface example has opened beside the user's project");
        } else {
            compare(Session.project, null, "Scientific tutorials wait for the learner to create a project");
            const steps = tutorialEntries().find(entry => entry.id === id).steps;
            const createStep = steps.findIndex(step => step.target === "project.create");
            verify(createStep >= 0, "A scientific tutorial begins with the user's Create project action");
            compare(app.appBarCentralTabs.currentIndex, AppState.Page.Home, "The scientific lesson begins at Home Start");
            Ui.click(test, Probe, app, "home.start");
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return panel.shownStep - panel.firstStep === createStep && !panel.settling;
            }, 2000, "The learner's Start action advances to Project creation");
            Ui.expandGroup(test, Probe, app, "group.getStarted");
            Ui.click(test, Probe, app, "project.create");
            const dialog = SettingsProof.creationDialog(app);
            verify(dialog !== null, "The ownership witness uses the real Create project form");
            tryVerify(() => {
                OnboardingProbe.advanceClock(100);
                OnboardingProbe.incubate(app);
                return dialog.opened;
            }, 2000, "The creation form opens before the learner enters its name");
            dialog.projectParentDirectory = String(SettingsProof.emptyDirectory());
            const field = findChild(dialog, "createProject.name");
            const name = "owned_" + id.replace(/[^\w]/g, "_");
            verify(field !== null && SettingsProof.type(field, name), "The ownership witness supplies a real learner-entered project name");
            activate(dialog.standardButton(Dialog.Ok), "Create learner project");
            tryVerify(() => Session.project !== null && Session.project.name === name, 3000, "The learner's project exists before its ownership is exercised");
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
        let launchButton;
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            launchButton = Ui.find(Ui.windowRoot(app), "home.tutorials");
            return launchButton && launchButton.enabled && Ui.exposed(launchButton);
        }, 2000, "Home exposes its current Tutorials action before input");
        activate(launchButton, "Home Tutorials");
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            return chooser.opened;
        }, 2000, "The Tutorials chooser finishes opening before a script is selected");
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
        panel.step = entry.steps.length;
        panel.show();
        tryCompare(control("tutorial"), "atEnd", true, 2000, "The completion choices replace Next only at the final written step");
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
        if (name.includes(".tab."))
            tryCompare(item, "checked", true, 2000, "The actual tutorial accident input selects its requested tab: " + name);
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
        const steps = tutorialEntries().find(entry => entry.id === data.first).steps;
        const createStep = steps.findIndex(step => step.target === "project.create");
        // Project creation queues the next step's page. A press made before that
        // change races the authored step and need not leave Home selected.
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            return panel.shownStep - panel.firstStep > createStep &&
                   !panel.revealing && !panel.settling;
        }, 10000, "Creation advances to the next settled lesson card before the Home press");
        clickApp("appBar.tab.home");
        tutorials();
        const temporary = Session.project;
        const second = tutorialRow(data.second);
        const button = findChild(second, "tutorials.open." + data.second);
        verify(button !== null && !button.enabled, "An active tutorial disables the second lesson's actual opener");
        activate(second, "Attempt a second lesson");
        OnboardingProbe.advanceClock(500);
        verify(chooser.opened && panel.underway, "The refused press keeps the chooser and the first lesson open");
        compare(panel.tutorial.id, data.first, "A second lesson does not replace the first one");
        compare(Session.project, temporary, "A second lesson does not replace the temporary project");
        keyClick(Qt.Key_Escape);
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            return !chooser.visible;
        }, 2000, "Escape closes the chooser without consenting to project replacement");
        verify(waitForPolish(app), "The refused second selection finishes its actual page layout");
        rememberedIntact(before);
        if (panel.visible) {
            if (panel.atEnd && !panel.temporary)
                clickControl("tutorial.close");
            else if (panel.atEnd && panel.temporary)
                clickControl("tutorial.discard");
            else
                clickControl("tutorial.stop");
        }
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
