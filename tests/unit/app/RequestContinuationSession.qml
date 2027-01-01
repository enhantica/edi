// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import OnboardingAcceptance 1.0
import "TutorialWalk.js" as Walk
import "UiInteraction.js" as Ui

ExperimentWorkflowSession {
    id: test
    function cleanup() {
        const panel = findChild(app, "tutorialPanel");
        if (panel && panel.opened) panel.stop();
        const chooser = Probe.objectsWithProperty(app, "objectName").find(item => item.objectName === "tutorials");
        if (chooser && chooser.visible) chooser.close();
        cleanupOnlineControls();
    }
    function beginContinuationTutorial(id) {
        resetProject(false);
        launchTutorial(id);
        const panel = tutorialPanel();
        tryCompare(panel, "opened", true, 3000, "The actual written tutorial opens before its request is held");
        if (Session.project === null)
            verify(Session.createProject("request_tutorial", "Continuation owner", String(SettingsProof.emptyDirectory())),
                   "The file-staging witness creates its temporary tutorial owner through the ordinary Create route");
        tryVerify(() => Session.project !== null && !Session.project.calculating && Probe.datasetReady(Session.project), 5000,
                  "The tutorial owner is ready before creating a deferred request");
        return panel;
    }
    function pendingStaging(panel, check) {
        panel.stagedFolder = "";
        panel.filesSaved = false;
        panel.perform("files-saved");
        const waiting = panel.afterStaging;
        verify(waiting !== null && waiting.request !== undefined && waiting.request !== null,
               "Every pending tutorial continuation carries its actual returned request identity");
        waiting.check = check;
        return waiting;
    }
    function deliverTutorial(kind, request, folder) {
        if (kind === "success") Session.tutorialFilesStaged(request, folder);
        else Session.tutorialFilesFailed(request, "Independent earlier-request failure");
    }
    function check_tutorial_request_ownership_data() {
        const rows = [];
        for (const accident of ["repeat", "back", "stop-new", "new-tutorial", "project-replace", "source-change", "save-files"])
            for (const order of ["old-success", "old-failure", "new-before-old-success", "new-before-old-failure"])
                rows.push({tag:accident + "-" + order, accident:accident, order:order});
        return rows;
    }
    function check_tutorial_request_ownership(data) {
        let panel = beginContinuationTutorial(data.accident === "repeat" ? "lesson-2.1" : "lesson-2.2");
        let old = pendingStaging(panel, "structures:2");
        if (data.accident === "back") {
            panel.step = Math.min(1, panel.steps.length - 1);
            panel.back();
        } else if (data.accident === "stop-new" || data.accident === "new-tutorial") {
            panel.stop();
            launchTutorial(data.accident === "new-tutorial" ? "lesson-2.1" : "lesson-2.2");
            panel = tutorialPanel();
            tryCompare(panel, "opened", true, 3000, "A successor tutorial starts before the earlier reply is delivered");
        } else if (data.accident === "project-replace") {
            Session.closeProject();
            verify(Session.createProject("successor", "New request owner", String(SettingsProof.emptyDirectory())),
                   "A new project replaces the earlier continuation owner");
        } else if (data.accident === "source-change") {
            Session.onlineSources.add();
            Session.onlineSources.setKinds("new-source", ["structure", "data"]);
            const local = String(Qt.resolvedUrl("../../fixtures/online_sources/easydiffraction/"));
            Session.onlineSources.setUrl("new-source", local);
            compare(Session.onlineSources.urlOf("new-source"), local, "The source change uses a second local collection without a network transport");
        } else if (data.accident === "repeat") {
            // File-staging is a controller capability, not a promised step in any case recipe.
            const fixture = Object.assign({}, panel.tutorial, {steps: [
                {title: "Stage files", text: "Controlled staging input", target: "workflow.project.mainContent", check: "files-saved"},
                {title: "Done", text: "Staging complete", target: "workflow.project.mainContent"}
            ]});
            panel.tutorial = fixture;
            panel.step = 0;
            panel.filesSaved = false;
            panel.next();
            panel.next();
            old = panel.afterStaging;
            verify(old !== null, "Repeated Next retains its actual pending file request");
            old.check = "structures:2";
        }
        if (!panel.opened) {
            launchTutorial("lesson-2.2");
            panel = tutorialPanel();
            tryCompare(panel, "opened", true, 3000, "A closed predecessor is followed by a new admitted tutorial");
        }
        if (Session.project === null)
            verify(Session.createProject("request_successor", "Successor continuation owner", String(SettingsProof.emptyDirectory())),
                   "The successor tutorial creates its own ordinary project before requesting files");
        tryVerify(() => Session.project !== null && !Session.project.calculating && Probe.datasetReady(Session.project), 5000,
                  "The successor owner is ready before its independent pending request");
        const project = Session.project;
        const before = project.structures.count;
        const sameStep = data.accident === "repeat" || data.accident === "save-files";
        const current = pendingStaging(panel, "structures:" + (before + 1));
        if (sameStep)
            compare(current.request, old.request, "Asked again on the same step, the files already on their way are the ones it waits for");
        else
            verify(current.request !== old.request, "Different accepted tutorial requests have distinct identities");
        const folder = Qt.resolvedUrl("../../fixtures/online_sources/easydiffraction/");
        if (data.accident === "save-files") {
            const saved = Session.saveTutorialFiles(SettingsProof.emptyDirectory());
            verify(saved !== undefined && saved !== null && saved !== current.request, "Save files owns a separate request identity");
            panel.savingRequest = saved;
            Session.tutorialFilesFailed(saved, "Independent Save files refusal");
            compare(panel.afterStaging, current, "A Save files failure never clears an unrelated staging continuation");
            Session.tutorialFilesSaved(saved);
            compare(panel.afterStaging, current, "A Save files completion never consumes a staging continuation");
        }
        const oldKind = data.order.endsWith("success") ? "success" : "failure";
        if (sameStep) {
            // One request: its first reply settles it, and a second one finds nothing to do.
            const first = data.order.startsWith("new-before") ? "success" : oldKind;
            const done = first === "success" ? 1 : 0;
            deliverTutorial(first, current.request, folder);
            compare(panel.afterStaging, null, "The only request is settled by its first reply");
            compare(project.structures.count, before + done, "Its step is done once, and only when the files came");
            const kept = panel.stagedFolder;
            deliverTutorial(oldKind, current.request, Qt.resolvedUrl("../../fixtures/experiment_workflow/"));
            compare(panel.stagedFolder, kept, "A second reply to a settled request does not replace the folder");
            compare(project.structures.count, before + done, "A second reply does not do the step again");
            if (first === "failure")
                verify(pendingStaging(panel, "structures:" + (before + 1)).request !== current.request,
                       "After a failure the step can ask for its files again");
            return;
        }
        if (data.order.startsWith("new-before")) {
            deliverTutorial("success", current.request, folder);
            compare(panel.afterStaging, null, "The matching current reply consumes only its own continuation");
            compare(project.structures.count, before + 1, "The current continuation executes its actual action once");
            const acceptedFolder = panel.stagedFolder;
            deliverTutorial(oldKind, old.request, Qt.resolvedUrl("../../fixtures/experiment_workflow/"));
            compare(panel.stagedFolder, acceptedFolder, "An older reply cannot replace the already accepted folder");
            compare(project.structures.count, before + 1, "An older reply cannot replay a completed action");
        } else {
            deliverTutorial(oldKind, old.request, Qt.resolvedUrl("../../fixtures/experiment_workflow/"));
            compare(panel.afterStaging, current, "An earlier success or failure preserves the successor request's pending action");
            compare(project.structures.count, before, "The earlier reply cannot execute the successor action early");
            compare(panel.stagedFolder, "", "An earlier reply never publishes its folder under a successor request");
            deliverTutorial("success", current.request, folder);
            compare(panel.afterStaging, null, "The matching successor reply still completes after rejecting the earlier reply");
            compare(project.structures.count, before + 1, "The successor continuation executes its real action exactly once");
        }
    }
    function changeSources() {
        Session.onlineSources.add();
        Session.onlineSources.setKinds("new-source", ["structure", "data"]);
        Session.onlineSources.setUrl("new-source", String(Qt.resolvedUrl("../../fixtures/online_sources/easydiffraction/")));
    }
    function check_tutorial_goes_on_after_a_source_change() {
        const panel = beginContinuationTutorial("lesson-2.2");
        const project = Session.project;
        const before = project.structures.count;
        panel.stagedFolder = "";
        panel.perform("structure-file:lbco");
        verify(panel.afterStaging !== null, "Next on the step waits for the tutorial's files");
        const old = panel.afterStaging.request;
        let oldReplies = 0;
        const staged = (request, folder) => { oldReplies += request === old; };
        const failed = (request, message) => { oldReplies += request === old; };
        Session.tutorialFilesStaged.connect(staged);
        Session.tutorialFilesFailed.connect(failed);
        try {
            changeSources();
            compare(project.structures.count, before, "Nothing is loaded before the new files are there");
            tryVerify(() => project.structures.count === before + 1, 5000, "The step the user started is done without a second click");
            wait(300);
            compare(project.structures.count, before + 1, "The step is done once");
            compare(oldReplies, 0, "The request to the old source never answers");
        } finally {
            Session.tutorialFilesStaged.disconnect(staged);
            Session.tutorialFilesFailed.disconnect(failed);
        }
    }
    function chooseTutorialFilesFolder(panel, folder) {
        const action = findChild(panel.contentItem, "tutorial.saveFiles");
        verify(action !== null, "The written lesson has its actual Save tutorial files link");
        // Avoid the session's nested event pump while the native folder chooser is open.
        const point = Ui.pointerAfterFrame(test, app, action);
        mouseClick(action, point.x, point.y);
        tryVerify(() => panel.filesPicker !== null && panel.filesPicker.picker.visible, 3000,
                  "Pressing Save tutorial files opens the actual folder chooser");
        const picker = panel.filesPicker.picker;
        picker.selectedFolder = folder;
        compare(String(picker.selectedFolder), String(folder), "The chooser returns the folder selected for this attempt");
        picker.accept();
        verify(panel.savingRequest > 0, "The accepted chooser starts a fresh file request");
        return panel.savingRequest;
    }
    function saveTutorialFilesResult(folder) {
        const replies = [];
        const saved = id => replies.push({id, saved: true, reason: ""});
        const failed = (id, reason) => replies.push({id, saved: false, reason});
        Session.tutorialFilesSaved.connect(saved);
        Session.tutorialFilesFailed.connect(failed);
        try {
            const id = Session.saveTutorialFiles(folder);
            tryVerify(() => replies.some(reply => reply.id === id), 5000,
                      "The actual Session returns a terminal answer for this folder");
            const own = replies.filter(reply => reply.id === id);
            compare(own.length, 1, "The folder receives exactly one terminal answer");
            return own[0];
        } finally {
            Session.tutorialFilesSaved.disconnect(saved);
            Session.tutorialFilesFailed.disconnect(failed);
        }
    }
    function waitForTutorialCard(panel, step) {
        tryVerify(() => {
            OnboardingProbe.advanceClock(100);
            OnboardingProbe.incubate(app);
            return panel.underway && panel.step === step && panel.shownStep === step &&
                   !panel.revealing && !panel.settling && panel.opacity === 1;
        }, 5000, "The current authored card is shown and settled before the next press: " + step);
    }
    function pressTutorialCardButton(panel, name) {
        const button = findChild(panel.contentItem, name);
        verify(button && button.clickable, "The authored card has an enabled button: " + name);
        Ui.scrollIntoView(button);
        let exposed;
        tryVerify(() => {
            settle();
            // The callout scroll bar can cover its right edge in a short window.
            exposed = [0.5, 0.25, 0.75].map(x => Qt.point(button.width * x, button.height / 2))
                .find(point => Ui.visiblePointerPoint(app, button, point) && !Ui.pointerCover(app, button, point));
            return exposed !== undefined;
        }, 2000, "The tutorial button has an uncovered point inside the card: " + name);
        const point = Ui.pointerAfterFrame(test, app, button, exposed);
        let clicks = 0;
        const tally = () => ++clicks;
        button.clicked.connect(tally);
        try {
            mouseClick(button, point.x, point.y);
        } finally {
            button.clicked.disconnect(tally);
        }
        compare(clicks, 1, "One press reaches the actual tutorial button: " + name);
        settle();
    }
    function openTutorialFilesStep() {
        Session.closeProject();
        launchTutorial("lesson-2.2");
        const panel = tutorialPanel();
        tryVerify(() => {
            settle();
            return panel.opened && panel.opacity === 1 &&
                   (!panel.introducing || (panel.introShown && !panel.settling));
        }, 5000, "The selected tutorial opens and settles its introduction before input");
        if (panel.introducing)
            pressTutorialCardButton(panel, "tutorial.start");

        const step = panel.steps.findIndex(entry => entry.check === "files-saved" && entry.files);
        verify(step > panel.firstStep, "The authored lesson contains its Save tutorial files step");
        for (let index = panel.firstStep; index < step; ++index) {
            waitForTutorialCard(panel, index);
            if (panel.steps[index].target === "createProject.name") {
                const dialog = SettingsProof.creationDialog(app);
                verify(dialog !== null && dialog.visible, "The lesson creates its project in the isolated test folder");
                dialog.projectParentDirectory = String(SettingsProof.emptyDirectory());
            }
            pressTutorialCardButton(panel, "tutorial.next");
            Walk.waitForAdvance(test, OnboardingProbe, app, panel, index, 16, 5000);
        }
        waitForTutorialCard(panel, step);
        const action = findChild(panel.contentItem, "tutorial.saveFiles");
        verify(action && action.visible && action.enabled, "The settled Save tutorial files card offers its actual link");
        return panel;
    }
    function check_tutorial_saves_where_chosen_after_a_source_change() {
        const answers = [];
        const refused = [];
        const saved = id => answers.push({id, kind: "saved"});
        const failed = id => answers.push({id, kind: "failed"});
        Session.tutorialFilesSaved.connect(saved);
        Session.tutorialFilesFailed.connect(failed);
        try {
            exerciseTutorialFileChoices(refused);
            for (const choice of refused)
                compare(answers.filter(reply => reply.id === choice.id).map(reply => reply.kind),
                        ["failed"], "The " + choice.kind + " chooser request gets exactly one final answer, a refusal");
        } finally {
            Session.tutorialFilesSaved.disconnect(saved);
            Session.tutorialFilesFailed.disconnect(failed);
        }
    }
    function exerciseTutorialFileChoices(refused) {
        const panel = openTutorialFilesStep();
        const step = panel.step;
        const folder = name => SettingsProof.childUrl(mailbox, "tutorial-" + name);
        const refusal = /hrpt\.xye.*Choose another folder/;
        for (const kind of ["conflict", "link", "directory"]) {
            const id = chooseTutorialFilesFolder(panel, folder(kind));
            refused.push({id, kind});
            tryVerify(() => !panel.savingRequest && panel.waiting && refusal.test(panel.saveFailure), 5000,
                      "The chosen " + kind + " receives its own named refusal with folder advice");
            const note = findChild(panel.contentItem, "tutorial.waiting");
            verify(note !== null && note.visible && note.children.some(item => item.visible && refusal.test(item.text)),
                   "The refusal for the chosen " + kind + " is visible in the actual callout");
            compare(panel.step, step, "A refused folder leaves the user at the files step");
            verify(!panel.filesSaved, "A refused folder does not count as saving the files");
        }

        chooseTutorialFilesFolder(panel, folder("retry"));
        verify(!panel.filesSaved, "The files are still on their way when the sources change");
        changeSources();
        tryVerify(() => panel.filesSaved, 5000, "Saving the tutorial's files comes to its end without a second click");
        for (const name of ["lbco.cif", "hrpt.xye"]) {
            const expected = SettingsProof.fileObservation(folder("reference"), name);
            const first = SettingsProof.fileObservation(folder("retry"), name);
            verify(expected.exists && first.exists && first.base64 === expected.base64,
                   "The first successful save already contains the exact input: " + name);
        }
        compare(panel.saveFailure, "", "The new request clears the first folder's refusal");
        if (panel.step === step) {
            const next = findChild(panel.contentItem, "tutorial.next");
            verify(next !== null, "The lesson offers Next after the retry succeeds");
            click(next);
        }
        tryCompare(panel, "step", step + 1, 3000, "The user can proceed to the next authored step");

        verify(saveTutorialFilesResult(folder("retry")).saved,
               "A second save into the same folder succeeds with both files already there");
        verify(saveTutorialFilesResult(folder("identical")).saved,
               "An untouched file counts as already saved while the other input is written");
    }
    function check_tutorial_files_retry_after_write_failure_data() {
        return [{tag: "partial"}, {tag: "rival"}];
    }
    function check_tutorial_files_retry_after_write_failure(data) {
        const panel = openTutorialFilesStep();
        const step = panel.step;
        const folder = SettingsProof.childUrl(mailbox, "tutorial-partial");
        chooseTutorialFilesFolder(panel, folder);
        const refusal = "lbco.cif could not be saved completely. Choose another folder and try again.";
        tryCompare(panel, "waitText", refusal, 5000,
                   "The refusal names the file and offers another folder without asking the user to remove it");
        const note = findChild(panel.contentItem, "tutorial.waiting");
        verify(note !== null && note.visible && note.children.some(item => item.visible && item.text === refusal),
               "The complete write refusal is visible in the lesson");
        compare(panel.step, step, "A failed write keeps the lesson at its files step");
        verify(!panel.filesSaved, "A partial write is never reported as a save");
        const receipt = SettingsProof.fileObservation(mailbox, "write-receipt");
        verify(receipt.exists && /^write-after-open .*\/lbco\.cif$/m.test(receipt.text),
               "The observer wrote real bytes before returning ENOSPC for the tutorial input");
        const output = SettingsProof.fileObservation(folder, "lbco.cif");
        if (data.tag === "rival") {
            verify(/rival-file-created .*\/lbco\.cif$/m.test(receipt.text),
                   "A different writer takes the public name before the failed write returns");
            compare(output.text, "another program's bytes\n",
                    "Failure cleanup cannot remove or change another writer's file");
        }
        verify(!SettingsProof.fileObservation(folder, "hrpt.xye").exists,
               "The failed attempt does not save the second input after refusing the first");

        verify(SettingsProof.remove(mailbox, "write-receipt"), "The next attempt can write without the imposed failure");
        chooseTutorialFilesFolder(panel, SettingsProof.childUrl(mailbox, "tutorial-retry-after-fault"));
        tryVerify(() => panel.filesSaved, 5000, "Choosing another folder succeeds after the failed write");
        compare(panel.saveFailure, "", "The successful retry clears the previous write refusal");
    }
    function check_tutorial_producer_tags_each_terminal_reply() {
        beginContinuationTutorial("lesson-2.2");
        const replies = [];
        const staged = function(request, folder) { replies.push({request:request, kind:"staged"}); };
        const failed = function(request, reason) { replies.push({request:request, kind:"failed"}); };
        const saved = function(request) { replies.push({request:request, kind:"saved"}); };
        verify(typeof Session.tutorialFilesSaved === "function", "Save files has its own tagged terminal signal");
        Session.tutorialFilesStaged.connect(staged);
        Session.tutorialFilesFailed.connect(failed);
        Session.tutorialFilesSaved.connect(saved);
        try {
            const first = Session.stageTutorialFiles();
            const second = Session.saveTutorialFiles(SettingsProof.emptyDirectory());
            verify(first !== undefined && second !== undefined && first !== second,
                   "Each actual staging and Save files request returns its own identity");
            tryVerify(() => replies.some(row => row.request === first) && replies.some(row => row.request === second), 5000, "Both requested identities receive their own actual terminal outcomes");
            compare(replies.filter(row => row.request === first).length, 1, "The stage receiver carries its originating identity through exactly one terminal reply");
            compare(replies.filter(row => row.request === second).length, 1, "The Save files receiver carries its originating identity through exactly one terminal reply");
        } finally {
            Session.tutorialFilesStaged.disconnect(staged);
            Session.tutorialFilesFailed.disconnect(failed);
            Session.tutorialFilesSaved.disconnect(saved);
        }
    }
}
