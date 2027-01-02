// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls.Basic
import QtTest

import EasyApplication.Gui.Globals as EaGlobals

import edi.app
import "../projects/ExampleRoots.js" as ExampleRoots

TestCase {
    name: "TutorialWaitState"
    when: windowShown

    property var window: null
    property var panel: null

    Component {
        id: chooserMarker

        Item {
            objectName: "test.tutorialChooser"
            width: 18
            height: 18
        }
    }

    Component {
        id: lateControl

        Rectangle {
            readonly property alias moving: move.running

            objectName: "test.late"
            x: 300
            width: 60
            height: 30
            color: "gray"
            NumberAnimation on y {
                id: move

                from: 100
                to: 400
                duration: 1500
            }
        }
    }

    // Stands still between two jumps, as a control does on a computer too slow to draw its way.
    Component {
        id: jumpingControl

        Rectangle {
            property int jumps: 0
            readonly property alias moving: jump.running

            objectName: "test.jumping"
            x: 300
            y: 100 + 30 * jumps
            width: 60
            height: 30
            color: "gray"
            Timer {
                id: jump

                interval: 250
                repeat: true
                running: parent.jumps < 8
                onTriggered: ++parent.jumps
            }
        }
    }

    Component {
        id: narrowToolbar

        ToolbarLines {
            objectName: "test.chartToolbar"
            x: 8
            y: 180
            width: 65

            ChartToolButton {
                objectName: "test.chart.names"
                fontIcon: "font"
            }
            ChartToolButton {
                objectName: "test.chart.layout"
                fontIcon: "th"
            }
            ChartToolButton {
                objectName: "test.chart.export"
                fontIcon: "camera"
            }
        }
    }

    function initTestCase() {
        const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
        verify(component.status === Component.Ready, component.errorString());
        window = component.createObject(null);
        window.visible = true;
        panel = findChild(window, "tutorialPanel");
        verify(panel);
    }

    function cleanupTestCase() {
        window?.destroy();
    }

    function cleanup() {
        panel.stop();
        // Closed once it has faded out: until then no other tutorial starts.
        tryVerify(() => !panel.visible && panel.tutorial === null);
        // A dialog a test opened would lie over the next one's control.
        for (const dialog of AppState.openDialogs)
            dialog?.close();
        Session.closeProject();
    }

    function beginLesson(check, target = "", text = "Record the present state.") {
        panel.begin({
            id: "fixture-wait-state",
            title: "Test save and reopen",
            steps: [
                {
                    page: "home",
                    target: "",
                    files: false,
                    text: "Read this note."
                },
                {
                    page: "home",
                    target: target,
                    files: false,
                    text: text,
                    check: check
                },
                {
                    page: "home",
                    target: "",
                    files: false,
                    text: "Continue the lesson."
                }
            ]
        }, false);
        tryVerify(() => panel.opened);
        panel.forward();
        compare(panel.step, 1);
    }

    function stagingRequest(request) {
        return {
            request: request,
            run: panel.run,
            step: panel.step,
            project: Session.project,
            check: ""
        };
    }

    function test_browser_chooser_expires_after_its_cards() {
        panel.begin({
            id: "fixture-browser-chooser",
            title: "Test chooser ownership",
            completion: [],
            steps: [
                {
                    page: "home",
                    target: "project.load.zip",
                    check: "menu-closed:project.load.zip"
                },
                {
                    page: "home",
                    target: "",
                    check: "opened:project.zip"
                },
                {
                    page: "home",
                    target: "project.load.zip",
                    check: "menu-closed:project.load.zip"
                }
            ]
        }, true);
        tryVerify(() => panel.opened);
        const abandoned = panel.browserChooserGuard(true);
        verify(abandoned());
        panel.step = 1;
        panel.show();
        verify(!abandoned(), "a direct jump does not carry the chooser");
        panel.step = 0;
        panel.show();
        panel.savedProjects = {
            "project.zip": {
                name: "project.zip",
                fingerprint: "saved-project"
            }
        };
        const owns = panel.browserChooserGuard(true);
        panel.forward();
        compare(panel.step, 1);
        verify(owns(), "the paired chooser card accepts the pending ZIP");
        verify(!owns("project.zip", "different-project"), "a same-name project with different content cannot replace it");
        verify(!owns("other.zip", "saved-project"), "a different name cannot satisfy the authored route");
        verify(owns("project.zip", "saved-project"), "the actual saved project can replace it");
        panel.step = 2;
        verify(!owns(), "a later eligible card rejects the previous choice");
        panel.step = 0;
        verify(!owns(), "returning to the original card does not revive its choice");
    }

    function test_browser_save_receipt_belongs_to_the_requesting_card() {
        panel.begin({
            id: "fixture-browser-save",
            title: "Test save ownership",
            completion: [],
            steps: [
                {
                    page: "home",
                    target: "project.saveAs.zip",
                    check: "menu-closed:project.saveAs.zip"
                },
                {
                    page: "home",
                    target: "",
                    check: "saved-as:project.zip"
                },
                {
                    page: "home",
                    target: "",
                    check: "saved-as:project.zip"
                }
            ]
        }, true);
        tryVerify(() => panel.opened);
        const request = panel.browserSaveRequest();
        compare(request.downloadName, "project.zip");
        const abandoned = request.ownsSave;
        verify(abandoned());
        panel.step = 1;
        panel.show();
        verify(!abandoned(), "a direct jump does not carry the Save As receipt");
        panel.step = 0;
        panel.show();
        const owns = panel.browserSaveRequest().ownsSave;
        panel.forward();
        compare(panel.step, 1);
        verify(owns(), "the paired naming card accepts its Save As receipt");
        panel.step = 2;
        panel.show();
        verify(!owns(), "a later card in the same project cannot consume the old result");
    }

    function test_resolves_the_visible_toolbar_copy() {
        const host = ItemLocator.findAnywhere(window, "workflow.home.sidebarHost");
        verify(host?.parent);
        const toolbar = narrowToolbar.createObject(host.parent);
        verify(toolbar);
        tryVerify(() => toolbar.overflow.length > 0);
        const original = toolbar.overflow[0];
        verify(!ItemLocator.shown(original));
        panel.tutorial = {
            id: "fixture-toolbar-copy",
            title: "Test overflow target",
            completion: [],
            steps: [
                {
                    page: "home",
                    title: "Turn on an option",
                    text: "Click the icon.",
                    target: original.objectName
                }
            ]
        };
        verify(toolbar.revealTutorialControl(original));
        panel.open();
        tryVerify(() => panel.opened);
        const copyName = original.objectName + ".overflow";
        tryVerify(() => panel.locate(original.objectName)?.objectName === copyName);
        verify(ItemLocator.shown(panel.locate(original.objectName)));
        toolbar.closeTutorialControl();
        tryVerify(() => !ItemLocator.find(window, copyName));
        toolbar.destroy();
    }

    function test_stale_staging_cannot_publish_or_clear_current_request() {
        beginLesson("");
        const oldRun = stagingRequest(100);
        panel.afterStaging = oldRun;
        panel.stop();
        tryVerify(() => !panel.opened);
        beginLesson("");
        const live = stagingRequest(101);
        compare(live.step, oldRun.step);
        verify(live.run !== oldRun.run);
        panel.afterStaging = live;
        Session.tutorialFilesStaged(oldRun.request, "file:///discarded");
        compare(panel.afterStaging.request, live.request);
        compare(panel.stagedFolder, "");

        panel.back();
        compare(panel.afterStaging, null);
        panel.forward();
        compare(panel.step, live.step);
        Session.tutorialFilesStaged(live.request, "file:///discarded");
        compare(panel.stagedFolder, "");

        // A delivered callback with the original request record must still check its run.
        panel.afterStaging = oldRun;
        Session.tutorialFilesStaged(oldRun.request, "file:///discarded");
        compare(panel.stagedFolder, "");

        const current = stagingRequest(102);
        panel.afterStaging = current;
        Session.tutorialFilesStaged(current.request, "file:///current");
        compare(panel.afterStaging, null);
        compare(panel.stagedFolder, "file:///current");
    }

    function test_the_card_says_why_its_file_did_not_arrive() {
        const reason = "lemans.irf could not be fetched: Host not found";
        beginLesson("instrument-file:lemans.irf");
        const label = findChild(window, "tutorial.waiting");
        const earlier = stagingRequest(201);
        panel.afterStaging = stagingRequest(202);
        Session.tutorialFilesFailed(earlier.request, reason);
        verify(!label.visible, "an earlier request's failure is not this step's");
        Session.tutorialFilesFailed(202, reason);
        compare(panel.waitText, reason);
        verify(label.visible);
        // The card follows the page four times a second and keeps the reason.
        wait(600);
        compare(panel.waitText, reason);

        panel.perform(panel.current.check);
        verify(panel.afterStaging !== null, "Next asks again");
        panel.updateWait();
        verify(panel.waitText !== reason);
        Session.tutorialFilesFailed(panel.afterStaging.request, reason);
        compare(panel.waitText, reason);
        panel.back();
        panel.forward();
        verify(!panel.waiting);
    }

    // Stopped and begun again at once: the first card is still on its way out.
    function test_a_new_tutorial_drops_the_reason_of_the_one_before() {
        const reason = "lemans.irf could not be fetched: Host not found";
        beginLesson("instrument-file:lemans.irf");
        const label = findChild(window, "tutorial.waiting");
        tryVerify(() => !panel.settling);
        panel.afterStaging = stagingRequest(202);
        Session.tutorialFilesFailed(202, reason);
        verify(label.visible);
        panel.back();
        compare(panel.leavingWait, reason);
        panel.stop();
        verify(panel.visible && !panel.opened, "the card still fades");

        beginLesson("files-saved");
        compare(panel.leavingWait, "");
        verify(!label.visible);
    }

    // The link Save tutorial files, and Next in the browser, save the files themselves (saveFiles). The folder cannot be
    // made, so nothing is written.
    function test_the_card_says_why_its_files_were_not_saved_data() {
        return [
            {
                tag: "a card that asks for them",
                check: "files-saved"
            },
            {
                tag: "a card that asks for nothing",
                check: ""
            }
        ];
    }
    function test_the_card_says_why_its_files_were_not_saved(data) {
        const reason = "lemans.irf could not be fetched: Host not found", folder = "file:///proc/no-such-folder";
        beginLesson(data.check);
        const label = findChild(window, "tutorial.waiting");
        panel.saveFiles(folder);
        Session.tutorialFilesFailed(panel.savingRequest, reason);
        compare(panel.waitText, reason);
        verify(label.visible);
        wait(600);
        compare(panel.waitText, reason, "the card keeps it");

        panel.saveFiles(folder);
        verify(!label.visible, "a new try clears it");
        const request = panel.savingRequest;
        panel.back();
        Session.tutorialFilesFailed(request, reason);
        verify(!panel.waiting, "it is not said on another card");

        panel.forward();
        panel.saveFiles(folder);
        Session.tutorialFilesFailed(panel.savingRequest, reason);
        verify(label.visible);
        panel.saveFiles(folder);
        Session.tutorialFilesSaved(panel.savingRequest);
        verify(panel.filesSaved && !label.visible);
    }

    function test_wait_explains_the_next_unsatisfied_check_and_clears_on_back() {
        const marker = chooserMarker.createObject(window.contentItem);
        beginLesson("menu-closed:test.tutorialChooser;files-saved");
        verify(!panel.waiting);
        panel.waitStep = panel.step;
        panel.updateWait();
        compare(panel.waitText, panel.waitReason("menu-closed:test.tutorialChooser"));
        marker.visible = false;
        tryCompare(panel, "waitText", panel.waitReason("files-saved"));

        panel.back();
        panel.forward();
        compare(panel.step, 1);
        compare(panel.waitText, "");
        verify(!panel.waiting);
        marker.destroy();
    }

    function test_hint_names_the_action_on_the_card_data() {
        return [
            {
                tag: "apply-text",
                target: "text.apply",
                check: "field:project.title=My project",
                hint: "Click the save button above the Text editor to apply your edit."
            },
            {
                tag: "undo-title",
                target: "appBar.button.undo",
                check: "field:project.title=Original",
                hint: "Click Undo in the app bar first."
            },
            {
                tag: "graph-box",
                target: "magnetic.node.15.card",
                check: "checked:magnetic.node.15.card=true",
                hint: "Click the highlighted magnetic group in the graph first."
            },
            {
                tag: "list-toggle",
                target: "magnetic.listView",
                check: "checked:magnetic.listView=true",
                hint: "Click the list button in the magnetic symmetry dialog first."
            },
            {
                tag: "shared-checkbox",
                target: "parameters.shared@experiments.senju_1.extinction.coefficient_11",
                check: "share:experiments.senju_1.extinction.coefficient_11",
                hint: "Tick the highlighted Shared box first."
            },
            {
                tag: "preference-tab",
                target: "appBar.button.toolTips",
                check: "open:preferences.tab.updates",
                hint: "Open the Updates tab in Preferences first."
            },
            {
                tag: "source-id",
                target: "onlineLoad.field.id",
                check: "field:onlineLoad.field.id=cosio",
                hint: "Enter cosio in the ID field first."
            },
            {
                tag: "load-data-source",
                target: "experiments.load.dataWeb",
                check: "web-dialog:data",
                hint: "Choose From online database… in the Load menu first."
            }
        ];
    }

    function test_hint_names_the_action_on_the_card(data) {
        beginLesson(data.check, data.target);
        compare(panel.waitReason(data.check), data.hint);
    }

    function test_blocked_next_places_the_grown_card_and_keeps_it_opaque() {
        beginLesson("opened-local:lbco_ai");
        tryVerify(() => !panel.settling && panel.shownStep === 1 && panel.opacity === 1);
        const height = panel.height;
        compare(panel.waitText, "");
        panel.forward();
        tryCompare(panel, "waitText", "Open lbco_ai in the file dialog first.");
        tryVerify(() => panel.height > height);
        const rect = ItemLocator.sceneRect(panel.background);
        compare(panel.opacity, 1);
        compare(panel.step, 1);
        verify(rect.x >= 0 && rect.x + rect.width <= window.width);
        verify(rect.y >= 0 && rect.y + rect.height <= window.height);
    }

    // Frame by frame: the card gets fainter over its own page, is gone before the next step's page shows, and comes back
    // little by little once that has settled.
    function test_the_card_fades_out_before_the_page_changes() {
        const steps = [["project", ""], ["home", "home.start"], ["project", ""], ["home", ""]].map(([page, target]) => ({
                    page: page,
                    target: target,
                    files: false,
                    text: "Read this note."
                }));
        verify(Session.startUntitledProject());
        panel.begin({
            id: "fixture-fade",
            title: "Test the fade",
            steps: steps
        }, false);
        tryVerify(() => panel.opened && !panel.settling && panel.opacity === 1, 10000);
        const frames = [];
        const note = () => frames.push([panel.opacity, EaGlobals.Vars.appBarCurrentIndex]);
        for (const forward of [true, true, true, false]) {
            const from = EaGlobals.Vars.appBarCurrentIndex;
            frames.length = 0;
            window.frameSwapped.connect(note);
            if (forward)
                panel.forward();
            else
                panel.back();
            tryVerify(() => !panel.settling && panel.opacity === 1 && EaGlobals.Vars.appBarCurrentIndex !== from, 10000);
            window.frameSwapped.disconnect(note);
            const before = frames.filter(([, page]) => page === from).map(([opacity]) => opacity);
            const told = JSON.stringify(frames);
            verify(before.some(opacity => opacity > 0 && opacity < 1), told);
            compare(before[before.length - 1], 0, told);
            verify(before.every((opacity, i) => i === 0 || opacity <= before[i - 1]), told);
            const first = frames.findIndex(([, page]) => page !== from);
            compare(frames[first][0], 0, told);
            const after = frames.slice(first).map(([opacity]) => opacity);
            verify(after.some(opacity => opacity > 0 && opacity < 1), told);
            verify(after.every((opacity, i) => i === 0 || opacity >= after[i - 1]), told);
        }
    }

    // The user a step ahead: while a step only explains, doing what the next one asks goes on past that one.
    function begin(steps) {
        panel.begin({
            id: "fixture-ahead",
            title: "A step ahead",
            steps: steps.map(step => Object.assign({
                    page: "home",
                    target: "home.start",
                    files: false,
                    text: "Read this note."
                }, step))
        }, false);
        rests(0);
    }
    function rests(step) {
        tryVerify(() => panel.opened && panel.step === step && panel.shownStep === step && !panel.settling && panel.opacity === 1, 10000, `step ${step}`);
    }
    function test_a_step_that_explains_is_passed_by_the_next_action() {
        verify(Session.startUntitledProject());
        begin([
            {},
            {
                target: "appBar.tab.project",
                check: "page:project"
            },
            {
                page: "project",
                target: "appBar.tab.structure"
            },
            {
                page: "project",
                target: "appBar.tab.home"
            }
        ]);
        wait(600);
        compare(panel.step, 0);
        AppState.open(AppState.Page.Project);
        rests(2);
        // Back as always: to the action, then to the explaining step, and it stays there.
        panel.back();
        rests(1);
        panel.back();
        rests(0);
        wait(600);
        compare(panel.step, 0);
        // Done once more, it counts once more.
        AppState.open(AppState.Page.Project);
        rests(2);
    }
    function test_what_was_done_before_a_step_does_not_pass_it() {
        verify(Session.startUntitledProject());
        // True by the step's own page.
        begin([
            {
                page: "project",
                target: "appBar.tab.structure"
            },
            {
                page: "project",
                target: "appBar.tab.project",
                check: "page:project"
            },
            {
                target: "home.start"
            }
        ]);
        wait(600);
        compare(panel.step, 0);
        AppState.open(AppState.Page.Home);
        wait(600);
        compare(panel.step, 0);
        AppState.open(AppState.Page.Project);
        rests(2);
    }
    function test_no_step_after_the_action_keeps_the_card() {
        verify(Session.startUntitledProject());
        begin([
            {},
            {
                target: "appBar.tab.project",
                check: "page:project"
            }
        ]);
        AppState.open(AppState.Page.Project);
        wait(900);
        compare(panel.step, 0);
        verify(panel.opened);
    }
    // Lesson 5.2: Analyse clicked while its step 24 only explains the list of vectors.
    function test_lesson_52_analyse_clicked_a_step_early() {
        verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_cosio-d20/project")), Session.lastError);
        AppState.open(AppState.Page.Experiment);
        tryVerify(() => AppState.kChart?.shown && !Session.project.calculating, 20000);
        const lesson = ApplicationInfo.tutorials().find(entry => entry.id === "lesson-5.2");
        const first = lesson.steps.findIndex(step => step.target === "kSearch.findK");
        panel.begin({
            id: lesson.id,
            title: lesson.title,
            steps: lesson.steps.slice(first, first + 6)
        }, false);
        rests(0);
        // The marks of the steps before.
        tryVerify(() => ItemLocator.findAnywhere(window, "kSearch.mark")?.visible, 20000);
        ItemLocator.findAnywhere(window, "kSearch.mark").click();
        tryVerify(() => AppState.kChart.peakMode);
        Session.project.clearKMarks();
        Session.project.toggleKMarkAt(28, 0);
        Session.project.toggleKMarkAt(48.6, 0);
        tryVerify(() => AppState.kChart.peakMarks.length === 2);
        panel.forward();
        tryVerify(() => panel.step === 1 && panel.shownStep === 1 && !panel.settling && panel.opacity === 1, 40000);
        compare(panel.current.title, "Read the ranked vectors");
        const analyse = ItemLocator.findAnywhere(window, "chart.kVectorPopup.analyse");
        verify(analyse && analyse.enabled);
        const vectors = ItemLocator.findAnywhere(window, "chart.kVectors");
        vectors.currentIndex = AppState.kChart.kVectorPopup.rows.findIndex(row => row.label === "Γ");
        verify(vectors.currentIndex >= 0);
        analyse.clicked();
        tryVerify(() => panel.step === 3 && panel.shownStep === 3 && !panel.settling, 20000);
        compare(panel.current.title, "Read the candidate groups");
        tryCompare(panel, "opacity", 1);
        panel.back();
        tryVerify(() => panel.shownStep === 2 && !panel.settling);
        wait(600);
        compare(panel.step, 2);
        panel.back();
        tryVerify(() => panel.shownStep === 1 && !panel.settling);
        wait(600);
        compare(panel.step, 1);
    }

    // A dialog nobody asked for, over the step's control: the card goes, the status bar keeps the step.
    function test_a_dialog_over_the_control_takes_the_card_away() {
        begin([
            {
                target: "home.about"
            },
            {
                target: "about.licences"
            }
        ]);
        const about = findChild(window, "about");
        verify(about);
        about.open();
        tryVerify(() => about.opened);
        verify(panel.covers(about), "the dialog lies over the control");
        tryCompare(panel, "opacity", 0);
        verify(panel.opened && !panel.outlineBox.visible);
        const strip = ItemLocator.findAnywhere(window, "statusBar.tutorial.progress");
        verify(strip.visible && strip.text.includes("1"), strip.text);
        about.close();
        rests(0);
        verify(panel.outlineBox.visible);
        // The next step's control is in the dialog: its card stays.
        about.open();
        tryCompare(panel, "opacity", 0);
        panel.forward();
        rests(1);
        wait(400);
        compare(panel.opacity, 1);
        about.close();
    }
    // One the step's own control opens is part of the step.
    function test_a_dialog_the_step_asks_for_keeps_the_card() {
        begin([
            {
                target: "home.about",
                check: "files-saved"
            },
            {}
        ]);
        ItemLocator.findAnywhere(window, "home.about").clicked();
        const about = findChild(window, "about");
        tryVerify(() => about.opened);
        wait(400);
        verify(panel.covers(about));
        compare(panel.opacity, 1);
        about.close();
    }

    // The dialog is the action's, and only as long as that step lasts: neither the next step nor Back to this one has it.
    // The next step has a control of its own: a press on that one would be the next step's too.
    function test_a_dialog_is_asked_for_by_its_step_alone() {
        begin([
            {
                target: "home.about",
                check: "files-saved"
            },
            {
                target: "home.survey"
            }
        ]);
        ItemLocator.findAnywhere(window, "home.about").clicked();
        const about = findChild(window, "about");
        tryVerify(() => about.opened);
        verify(panel.covers(about), "the dialog the step asked for lies over its control");
        tryVerify(() => !panel.covered && panel.uncovered === 1 && panel.opacity === 1, 5000,
            "the card of the step that asked for the dialog stays whole");
        // Longer than a fade lasts: none begins a moment later.
        wait(400);
        compare(panel.opacity, 1, "the card still stands when a fade would have ended");
        ++panel.step;
        panel.show();
        tryVerify(() => panel.shownStep === 1 && !panel.settling, 10000);
        verify(panel.covers(about));
        tryCompare(panel, "opacity", 0);
        panel.back();
        tryVerify(() => panel.shownStep === 0 && !panel.settling, 10000);
        tryVerify(() => panel.covered && panel.uncovered === 0 && panel.opacity === 0, 5000,
            "back at the step, the dialog is no longer its own: the card is faded out");
        about.close();
        rests(0);
    }

    // Opened after Next, but not by it: it is nobody's either.
    function test_a_dialog_right_after_next_takes_the_card_away() {
        begin([
            {
                target: "home.about",
                check: "opened-local:lbco_ai"
            },
            {}
        ]);
        panel.forward();
        const about = findChild(window, "about");
        about.open();
        tryVerify(() => about.opened);
        verify(panel.covers(about));
        tryCompare(panel, "opacity", 0);
        compare(panel.step, 0);
        about.close();
        rests(0);
    }

    // Until the old card is gone nothing of the next step is there.
    function test_the_old_step_stays_whole_until_its_card_is_gone() {
        verify(Session.startUntitledProject());
        const toolbar = narrowToolbar.createObject(ItemLocator.findAnywhere(window, "workflow.home.sidebarHost").parent);
        tryVerify(() => toolbar.overflow.length > 0);
        panel.start({
            id: "fixture-keep",
            title: "Keep or close",
            project: "temporary",
            start: "aside",
            completion: ["discard", "keep"],
            steps: ["First", "Middle", "Last"].map(title => ({
                        page: "home",
                        target: "home.start",
                        files: false,
                        title: title,
                        text: `${title} text.`
                    }))
        });
        rests(0);
        verify(Session.hasProjectSetAside);
        panel.forward();
        rests(1);
        const side = panel.side;
        verify(side !== "");
        verify(toolbar.revealTutorialControl(toolbar.overflow[0]));
        panel.revealedToolbar = toolbar;
        const button = name => ItemLocator.find(window, name);
        const title = findChild(window, "tutorial.title"), ending = findChild(window, "tutorial.end");
        const seen = [];
        const note = () => {
            const next = button("tutorial.next"), keep = button("tutorial.keep"), strip = button("statusBar.tutorial.next");
            if (panel.opacity > 0 && panel.settling)
                seen.push([title.text, panel.side, panel.outlineBox.visible, ending.visible, next !== null, keep !== null, strip?.clickable, panel.revealedToolbar !== null].join());
        };
        window.frameSwapped.connect(note);
        button("tutorial.next").clicked();
        tryVerify(() => panel.shownStep === 2 && !panel.settling, 10000);
        window.frameSwapped.disconnect(note);
        verify(seen.length > 0);
        verify(seen.every(one => one === ["Middle", side, true, false, true, false, true, true].join()), JSON.stringify(seen));
        compare(panel.revealedToolbar, null);
        rests(2);
        verify(Session.hasProjectSetAside, "the project set aside is still there");
        verify(ending.visible);
        button("tutorial.keep").clicked();
        tryVerify(() => !panel.opened);
        verify(!Session.hasProjectSetAside);
        toolbar.destroy();
    }

    // A fit counts where it was started: one begun on the step before ends without passing the fit the next step asks.
    function test_a_fit_begun_a_step_earlier_does_not_pass_the_next_fit() {
        const results = Preferences.showFitResults;
        Preferences.showFitResults = false;
        verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
        const fit = Session.project.fit;
        tryVerify(() => !Session.project.calculating && fit.available && Session.project.readyForEdit(), 60000);
        begin([
            {},
            {},
            {
                check: "fit-done"
            },
            {}
        ]);
        fit.start();
        verify(fit.running);
        panel.forward();
        tryVerify(() => panel.fitsDone === 1, 120000);
        rests(1);
        wait(700);
        compare(panel.step, 1);
        // Its own fit does.
        tryVerify(() => Session.project.readyForEdit(), 30000);
        fit.start();
        tryVerify(() => panel.fitsDone === 2, 120000);
        rests(3);
        Preferences.showFitResults = results;
    }

    // Lesson 1.1: Show, a preference kept from before, comes with a page still being made. That is no choice.
    Component {
        id: showChoice

        ComboBox {
            objectName: "test.show"
            model: ["Everything", "Editable"]
            currentIndex: 1
            x: 300
            y: 300
        }
    }
    function test_a_choice_that_was_there_late_does_not_pass_a_step() {
        begin([
            {},
            {
                target: "test.show",
                check: "pick:test.show=Editable"
            },
            {}
        ]);
        wait(600);
        window.requestActivate();
        tryVerify(() => window.active);
        const show = showChoice.createObject(window.contentItem);
        wait(900);
        compare(panel.step, 0);
        // Set by the app, not chosen.
        show.currentIndex = 0;
        wait(400);
        show.currentIndex = 1;
        wait(600);
        compare(panel.step, 0);
        show.currentIndex = 0;
        wait(400);
        show.forceActiveFocus();
        keyClick(Qt.Key_Down);
        compare(show.currentText, "Editable");
        rests(2);
        show.destroy();
    }
    // The same on the step that asks for it: its own control comes late, set already.
    function test_a_choice_that_was_there_late_does_not_pass_its_own_step() {
        begin([
            {},
            {
                target: "test.show",
                check: "pick:test.show=Editable"
            },
            {}
        ]);
        panel.forward();
        tryVerify(() => panel.shownStep === 1 && !panel.settling, 10000);
        const show = showChoice.createObject(window.contentItem);
        wait(900);
        compare(panel.step, 1);
        // As any step whose state was there before it, it waits for Next.
        panel.forward();
        rests(2);
        show.destroy();
    }
    // The lesson itself, Show left at Everything by an earlier run of it.
    function test_lesson_11_show_kept_from_before_is_no_choice() {
        const kept = Preferences.textShow;
        Preferences.textShow = "everything";
        verify(Session.openProject(Qt.resolvedUrl("../../../tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project")), Session.lastError);
        const lesson = ApplicationInfo.tutorials().find(entry => entry.id === "lesson-1.1");
        const first = lesson.steps.findIndex(step => step.title === "Note the Show setting");
        panel.begin({
            id: lesson.id,
            title: lesson.title,
            steps: lesson.steps.slice(first, first + 3)
        }, false);
        tryVerify(() => panel.shownStep === 0 && !panel.settling && ItemLocator.find(window, "text.show") !== null, 30000);
        wait(1200);
        compare(panel.step, 0);
        const show = ItemLocator.find(window, "text.show");
        show.activated(0);
        tryCompare(Preferences, "textShow", "editable");
        wait(600);
        show.activated(1);
        tryVerify(() => panel.shownStep === 2 && !panel.settling, 20000);
        compare(panel.current.title, "Read the added lines");
        Preferences.textShow = kept;
    }

    // The first card too shows only where it stands, and fades in once.
    function test_the_first_card_fades_in_once() {
        // The card of the test before may still be going.
        tryVerify(() => !panel.visible);
        const seen = [];
        const note = () => seen.push(panel.opacity);
        window.frameSwapped.connect(note);
        panel.begin({
            id: "fixture-first",
            title: "Test the first card",
            steps: [
                {
                    page: "home",
                    target: "home.start",
                    files: false,
                    text: "Read this note."
                }
            ]
        }, false);
        tryVerify(() => panel.opened && !panel.settling && !panel.fadingIn && panel.opacity === 1, 10000);
        window.frameSwapped.disconnect(note);
        const told = JSON.stringify(seen);
        verify(seen.every((opacity, i) => i === 0 || opacity >= seen[i - 1]), told);
        verify(seen.some(opacity => opacity > 0 && opacity < 1), told);
    }

    // A page still being made: its control comes late and moves on for a while. The card waits until it rests.
    function test_the_card_waits_for_a_late_control_to_rest() {
        begin([
            {},
            {
                target: "test.late"
            }
        ]);
        panel.forward();
        tryVerify(() => panel.settling);
        wait(2500);
        verify(panel.settling);
        const late = lateControl.createObject(window.contentItem);
        tryVerify(() => panel.opacity > 0, 10000);
        verify(!late.moving, `the card shows at ${late.y}`);
        rests(1);
        compare(panel.placedTarget, late);
        late.destroy();
    }

    function test_the_card_waits_for_a_jumping_control_to_rest() {
        begin([
            {},
            {
                target: "test.jumping"
            }
        ]);
        const jumping = jumpingControl.createObject(window.contentItem);
        panel.forward();
        tryVerify(() => panel.settling);
        tryVerify(() => !panel.settling, 10000);
        verify(!jumping.moving, `the card shows after ${jumping.jumps} jumps`);
        rests(1);
        compare(panel.placedTarget, jumping);
        jumping.destroy();
    }

    // The card is there soon after Next, about a second later; 2.5 s at the most.
    function test_the_next_card_comes_soon_data() {
        return [
            {
                tag: "no control",
                step: {
                    target: ""
                }
            },
            {
                tag: "a control on the page",
                step: {}
            },
            {
                tag: "a control on another page",
                step: {
                    page: "project",
                    target: "appBar.tab.structure"
                }
            }
        ];
    }
    function test_the_next_card_comes_soon(row) {
        const other = {};
        begin([other, row.step, other, row.step]);
        // The first time the page may still have to be built: this is about the card.
        for (const step of [1, 2]) {
            panel.forward();
            rests(step);
        }
        const from = Date.now();
        panel.forward();
        tryVerify(() => panel.shownStep === 3 && !panel.settling && panel.opacity === 1, 20000);
        const took = Date.now() - from;
        console.info(`the card of ${row.tag} took ${took} ms`);
        verify(took < 2500, `${took} ms`);
    }

    // One that goes and comes back does not hold the card for longer: six seconds in all.
    function test_a_control_that_comes_and_goes_holds_the_card_for_a_limited_time() {
        begin([
            {},
            {
                target: "test.late"
            }
        ]);
        panel.forward();
        const from = Date.now();
        const late = lateControl.createObject(window.contentItem);
        while (panel.settling && Date.now() - from < 12000) {
            late.visible = !late.visible;
            late.x += 5;
            wait(150);
        }
        verify(!panel.settling && Date.now() - from < 8000, `${Date.now() - from} ms`);
        late.destroy();
    }

    // Stop gives the user's project back at once, while the card still fades: nothing Next has put off reaches it.
    function test_a_download_ends_with_stop_data() {
        return [
            {
                tag: "download",
                check: "web-search:structure:lbco"
            },
            {
                tag: "Load menu",
                check: "web-dialog:structure"
            }
        ];
    }
    function test_a_download_ends_with_stop(row) {
        // None starts while the one before still closes.
        tryVerify(() => panel.tutorial === null);
        verify(Session.startUntitledProject());
        const mine = Session.project;
        panel.start({
            id: "fixture-stopped",
            title: "Test a stopped download",
            completion: ["discard", "keep"],
            project: "temporary",
            start: "aside",
            steps: ["", row.check, ""].map(check => ({
                        page: "home",
                        target: "",
                        files: false,
                        text: "Here.",
                        check: check
                    }))
        });
        panel.forward();
        rests(1);
        panel.forward();
        // The download's first step is due 250 ms after Next, and the card is gone 150 ms after Stop.
        wait(170);
        panel.stop();
        verify(!panel.opened);
        compare(Session.project, mine);
        const page = AppState.pageNow;
        wait(600);
        compare(AppState.pageNow, page);
        compare(panel.locate("structures.load.web"), null);
    }

    // Stopped while its last card still fades, a tutorial begins no step over the user's project, here one with the
    // experiment of its next fit in it too.
    function test_a_stopped_change_of_cards_leaves_the_project_alone() {
        tryVerify(() => panel.tutorial === null);
        verify(Session.openProject(ExampleRoots.fixedUrl("pd-neut-xray-cwl_pbso4-d1a-lab/project")), Session.lastError);
        tryVerify(() => Session.project?.experiments.count === 2);
        const mine = Session.project;
        mine.currentExperimentIndex = 0;
        panel.start({
            id: "fixture-stopped-change",
            title: "Test a stopped change of cards",
            completion: ["discard", "keep"],
            project: "temporary",
            start: "aside",
            steps: ["", "", "fit-done"].map(check => ({
                        page: "home",
                        target: "",
                        files: false,
                        text: "Here.",
                        check: check,
                        expectFree: check === "" ? undefined : ["experiments[lab].linked_structures[pbso4].scale"]
                    }))
        });
        tryVerify(() => panel.shownStep === 0 && !panel.settling, 10000);
        panel.forward();
        verify(panel.leaving);
        panel.stop();
        compare(Session.project, mine);
        wait(300);
        compare(mine.currentExperimentIndex, 0);
        compare(Session.project, mine);
    }

    // Back takes what Next has put off with it.
    function test_a_load_menu_ends_with_its_step() {
        beginLesson("web-dialog:structure");
        rests(1);
        panel.forward();
        panel.back();
        compare(panel.step, 0);
        wait(600);
        compare(AppState.pageNow, AppState.Page.Home);
        compare(panel.onlineDialog(), null);
    }

    function test_next_chooses_a_line_of_a_load_menu_data() {
        return [
            {
                tag: "status bar, menu open",
                button: "statusBar.tutorial.next",
                open: true
            },
            {
                tag: "status bar, menu closed",
                button: "statusBar.tutorial.next",
                open: false
            },
            {
                tag: "card, menu open",
                button: "tutorial.next",
                open: true
            },
            {
                tag: "the line itself",
                button: "structures.load.web",
                open: true
            }
        ];
    }
    // A press on the status bar closes the open menu, and a closing menu takes no click.
    function test_next_chooses_a_line_of_a_load_menu(row) {
        // The page starts a project of its own where there is none.
        AppState.open(AppState.Page.Structure);
        tryVerify(() => Session.project !== null);
        begin([
            {
                page: "structure",
                target: "structures.load",
                check: "menu:structures.load.web"
            },
            {
                page: "structure",
                target: "structures.load.web",
                check: "web-dialog:structure"
            },
            {
                page: "structure",
                target: ""
            }
        ]);
        panel.forward();
        rests(1);
        if (!row.open) {
            // The line of a closing menu is not chosen by a click on it either.
            const line = panel.locate("structures.load.web");
            line.menu.close();
            verify(line.visible);
            mouseClick(line);
            tryVerify(() => panel.locate("structures.load.web") === null);
            compare(panel.onlineDialog(), null);
            compare(panel.step, 1);
        }
        mouseClick(ItemLocator.find(window, row.button));
        tryVerify(() => panel.step === 2, 4000);
        compare(panel.onlineDialog()?.kind, "structure");
        panel.onlineDialog().close();
        tryVerify(() => panel.onlineDialog() === null);
    }

    // The user was quicker than Next: the line's question is up, and Next chooses no line a second time.
    function test_next_does_not_choose_a_line_twice() {
        verify(Session.openProject(ExampleRoots.fixedUrl("pd-neut-cwl_cosio-d20/project")), Session.lastError);
        AppState.open(AppState.Page.Experiment);
        begin(["", "web-dialog:data", ""].map(check => ({
                    page: "experiment",
                    target: "",
                    check: check
                })));
        panel.forward();
        rests(1);
        tryVerify(() => panel.menuButton("experiments.load.dataWeb")?.enabled ?? false);
        panel.forward();
        panel.press(panel.menuButton("experiments.load.dataWeb"));
        tryVerify(() => panel.locate("experiments.load.dataWeb")?.visible ?? false);
        panel.locate("experiments.load.dataWeb").click();
        tryVerify(() => panel.replaceQuestion() !== null);
        compare(panel.download?.stage, 0);
        const button = panel.menuButton("experiments.load.dataWeb");
        let pressed = 0;
        const note = () => ++pressed;
        button.clicked.connect(note);
        wait(900);
        button.clicked.disconnect(note);
        compare(pressed, 0);
        verify(panel.replaceQuestion() !== null);
        compare(panel.step, 1);
        // Cancel is the user's answer: it is not asked again.
        keyClick(Qt.Key_Escape);
        tryVerify(() => panel.replaceQuestion() === null);
        wait(900);
        compare(panel.replaceQuestion(), null);
        compare(panel.locate("experiments.load.dataWeb"), null);
    }

    // A card dragged aside stays there until it is gone.
    function test_a_dragged_card_goes_where_it_was_dragged() {
        begin([{}, {}]);
        const grip = findChild(window, "tutorial.grip");
        const from = Qt.point(panel.x, panel.y);
        mouseDrag(grip, grip.width / 2, grip.height / 2, 60, 40);
        tryVerify(() => Math.abs(panel.x - from.x) > 20 || Math.abs(panel.y - from.y) > 20);
        const at = `${panel.x} ${panel.y}`, seen = [];
        const note = () => {
            if (panel.opacity > 0 && panel.leaving)
                seen.push(`${panel.x} ${panel.y}`);
        };
        window.frameSwapped.connect(note);
        panel.forward();
        tryVerify(() => panel.shownStep === 1 && !panel.settling, 10000);
        window.frameSwapped.disconnect(note);
        verify(seen.length > 0 && seen.every(one => one === at), `${at}: ${seen}`);
    }

    // What came true while the cards changed is not done for the new step: it waits for Next.
    function test_a_state_from_the_change_of_cards_does_not_pass_the_step() {
        begin([
            {},
            {
                target: "home.start",
                check: "page:project"
            },
            {}
        ]);
        verify(Session.startUntitledProject());
        AppState.open(AppState.Page.Home);
        rests(0);
        panel.forward();
        tryVerify(() => panel.settling && !panel.leaving && !panel.revealing);
        AppState.open(AppState.Page.Project);
        tryVerify(() => panel.shownStep === 1 && !panel.settling, 10000);
        wait(800);
        compare(panel.step, 1);
        panel.forward();
        tryVerify(() => panel.shownStep === 2, 10000);
    }

    // Next does not wait for the card to stand: at its first frames the button is on and the Right key goes on.
    function test_a_card_fading_in_goes_on() {
        window.requestActivate();
        tryVerify(() => window.active);
        beginLesson("");
        tryVerify(() => !panel.settling && panel.shownStep === 1 && panel.fadingIn);
        const button = ItemLocator.findAnywhere(window, "tutorial.next");
        verify(button.enabled && button.clickable);
        verify(panel.opacity < 1);
        keyClick(Qt.Key_Right);
        compare(panel.step, 2);
    }

    // Fit is wider once a fit has ended: the card stays, and goes with its wait line, until the next step has its place.
    function test_the_card_stays_while_its_button_changes_its_text() {
        const marker = chooserMarker.createObject(window.contentItem);
        const button = chooserMarker.createObject(window.contentItem, {
            objectName: "statusBar.fit.test",
            x: 700,
            y: window.height - 40,
            width: 61
        });
        beginLesson("menu-closed:test.tutorialChooser", "statusBar.fit.test");
        tryVerify(() => !panel.settling && panel.shownStep === 1);
        tryCompare(panel, "side", "above");
        const bottom = () => Math.round(100 * (panel.y + panel.height)) / 100;
        const from = panel.x;
        // Moved, it is followed.
        button.x = 720;
        tryCompare(panel, "x", from + 20);
        // Also where its text changes in the same moment: its right edge has moved.
        button.width = 73;
        button.x = 690;
        tryCompare(panel, "x", from - 4);
        button.width = 61;
        button.x = 720;
        tryCompare(panel, "x", from + 20);
        const at = panel.x, foot = bottom(), high = panel.height;
        panel.forward();
        tryVerify(() => panel.waitText !== "" && panel.height > high);
        compare(bottom(), foot);
        const seen = [];
        const note = () => {
            if (panel.step === 1 || panel.settling)
                seen.push(panel.x);
        };
        panel.xChanged.connect(note);
        button.width = 73;
        button.x = 708;
        tryVerify(() => panel.placedTargetRect.width > 73);
        compare(panel.x, at);
        const tall = panel.height;
        marker.visible = false;
        tryCompare(panel, "step", 2);
        verify(panel.settling);
        // The reason why Next waited fades out with its card.
        waitForRendering(panel.contentItem);
        compare(panel.height, tall);
        compare(panel.x, at);
        compare(bottom(), foot);
        tryVerify(() => !panel.settling);
        panel.xChanged.disconnect(note);
        verify(seen.every(x => x === at), `${at}: ${seen}`);
        marker.destroy();
        button.destroy();
    }

    function test_result_close_does_not_repeat_the_card() {
        beginLesson("results-closed", "fit.results.ok", "Close the fit results with **OK**.");
        verify(panel.repeatsInstruction("results-closed", panel.waitReason("results-closed")));
    }
}
