// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import Qt.labs.folderlistmodel
import edi.app
import edi.app.test 1.0
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/RenderedTable.js" as Render

TestCase {
    id: test
    name: "SaveAsReplace"
    when: windowShown
    property var app
    property url root
    property url destination
    property url preparedSource
    property url source
    property url trash
    property string description: "The complete incoming project, not the displaced one"
    property alias outcome: finished
    Component { id: application; Main { visible: true; width: 1100; height: 740 } }
    SignalSpy { id: outsideQuestion; target: Session; signalName: "saveOverwriteNeeded" }
    SignalSpy { id: refused; target: Session; signalName: "refused" }
    SignalSpy { id: finished; target: AppState; signalName: "saveAsFinished" }
    SignalSpy { id: notices; target: Session.project; signalName: "message" }
    FolderListModel {
        id: destinationEntries
        showHidden: true
        showDirs: true
        showFiles: true
    }

    function init() {
        root = String(destination) === "" ? SettingsProof.emptyDirectory() : destination;
        trash = SettingsProof.emptyDirectory();
        TestFiles.archiveTrash(trash);
        source = String(preparedSource) === ""
            ? SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/correlations/polynomial-1"))
            : preparedSource;
        app = createTemporaryObject(application, null);
        verify(app && Session.openProject(source), "The save starts from a real independently authored project");
        outsideQuestion.clear();
        refused.clear();
        finished.clear();
    }
    function cleanup() {
        Session.closeProject();
        TestFiles.archiveTrash("");
        if (app) {
            app.close();
            app.destroy();
        }
        app = null;
    }
    function location(name) {
        return Session.projectDirectoryUrl(SettingsProof.localPath(root) + "/" + name);
    }
    function bytes(name) {
        const observed = SettingsProof.fileObservation(root, name);
        verify(!observed.error && observed.exists && observed.base64.length > 0,
               "The physical archive is independently readable: " + name);
        return observed.base64;
    }
    function prepare(suffix, own) {
        const name = "occupied." + suffix;
        const old = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/loop_parameter_ids/line-segment"));
        verify(Session.openProject(old), "The existing archive has an independently different project");
        verify(Session.saveProjectAs(location(name), true, true), "The existing file is a complete archive of the requested kind");
        verify(Session.openProject(own ? location(name) : source), "The save owns the requested source project");
        Session.project.description = description;
        tryVerify(() => Session.project.readyForEdit() && Session.project.modified, 5000,
                  "A real unsaved project edit is ready before Save As");
        return name;
    }
    function press(item, message) {
        verify(item && item.visible && item.enabled && item.width > 0 && item.height > 0, message);
        mouseClick(item, item.width / 2, item.height / 2);
    }
    function button(container, label) {
        // A dialog is no item: its text and its buttons are in its content and its footer.
        const dialog = typeof container.accept === "function";
        const items = dialog ? Render.descendants(container.contentItem).concat(Render.descendants(container.footer)) : Render.descendants(container);
        return items.find(item =>
            item.visible && typeof item.clicked === "function" &&
            typeof item.text === "string" && label.test(item.text.replace(/&/g, "")));
    }
    function openPicker(suffix, copy = false) {
        // Use the ordinary menu action and the chooser's own filename and Save controls.
        if (suffix === "h5")
            AppState.saveAsNexusRequested(copy);
        else
            AppState.saveAsFormatRequested(true, copy);
        let picker;
        tryVerify(() => {
            const dialogs = SettingsProof.projectFileDialogs(app, false);
            picker = dialogs.length === 1 ? dialogs[0] : null;
            return picker !== null;
        }, 5000, "One actual file chooser belongs to the archive Save As");
        picker.currentFolder = root;
        return picker;
    }
    function submitName(name) {
        const field = findChild(app, "fileNameTextField");
        press(field, "The file chooser exposes a clickable filename field");
        tryCompare(field, "activeFocus", true, 2000, "The filename field receives focus from a real press");
        verify(SettingsProof.type(field, name), "The filename field receives the exact typed destination");
        compare(field.text, name, "The chooser receives the unmodified entered name");
        const popup = findChild(app, "FileDialog");
        verify(popup !== null, "The actual file chooser has a rendered popup");
        press(button(popup, /^Save$/), "The real file chooser enables Save for the entered name");
    }
    function choose(suffix, name) {
        const picker = openPicker(suffix);
        submitName(name);
        return picker;
    }
    function decision(pickerOnly = false) {
        return Probe.objectsWithProperty(app, "title").find(item =>
            item.visible && typeof item.accept === "function" && typeof item.reject === "function" &&
            (!pickerOnly || item.objectName !== "save.overwrite") &&
            /replace|overwrite|save over/i.test(item.title));
    }
    function newNameQuestion() {
        tryVerify(() => decision() || finished.count > 0 || Session.lastError !== "", 3000,
                  "Save As either shows the replacement question or supplies a definite outcome");
        const confirm = decision();
        verify(confirm, "An existing archive asks before any write. Actual outcome: " + Session.lastError);
        return confirm;
    }
    function settled(picker) {
        tryVerify(() => !picker.visible && !decision() && !Session.saveGoesOn() && finished.count > 0,
                  5000, "The answered Save As reaches a settled outcome");
    }
    function entries(folder) {
        destinationEntries.folder = "";
        destinationEntries.folder = folder;
        tryCompare(destinationEntries, "status", FolderListModel.Ready, 3000,
                   "The independent directory listing finishes reading the destination");
        return Array.from({length: destinationEntries.count}, (_, i) =>
                              destinationEntries.get(i, "fileName")).sort();
    }
    function allLeft(...names) {
        compare(entries(root), names.sort(),
                "Only the expected entries remain beside the save, including hidden directories");
    }
    function preservedFile(name, before, beside) {
        const folder = beside ? root : trash;
        const files = entries(folder).filter(entry => !beside || entry !== name);
        compare(files.length, 1, "Exactly one complete displaced file is retained");
        const dot = name.lastIndexOf(".");
        verify(files[0].startsWith(name.slice(0, dot) + " (replaced ") &&
               files[0].endsWith(name.slice(dot)), "The backup name identifies the replaced archive");
        compare(SettingsProof.fileObservation(folder, files[0]).base64, before,
                "The preserved file contains every byte of the displaced archive");
        allLeft(...(beside ? [name, files[0]] : [name]));
        if (beside)
            compare(entries(trash), [], "The unavailable trash receives no file");
        return files[0];
    }
    function verifyReopens(name, ownedOriginal) {
        const expected = SettingsProof.projectFolderBytes(ownedOriginal);
        const members = Object.keys(expected).filter(key => key !== "project.edi");
        verify(members.some(key => key.startsWith("analysis/")) &&
               members.some(key => key.startsWith("structures/")) &&
               members.some(key => key.startsWith("experiments/")),
               "The independent incoming project supplies analysis, structure and experiment records");
        Session.closeProject();
        verify(Session.openProject(location(name)), "The normal loader reopens the replaced archive");
        compare(Session.project.description, description, "The reopened metadata contains the incoming edit");
        const reopened = SettingsProof.projectFolderBytes(Session.projectDirectoryUrl(Session.project.path));
        compare(Object.keys(reopened).sort(), ["project.edi", ...members].sort(),
                "The new archive contains exactly the incoming project members");
        for (const key of members)
            compare(reopened[key], expected[key], "The complete saved record is retained: " + key);
    }
    function test_existing_archive_data() {
        const rows = [];
        for (const suffix of ["zip", "h5"])
            for (const mode of ["replace", "replace-without-trash", "decline", "changed"])
                rows.push({tag: suffix + "-" + mode, suffix, mode});
        return rows;
    }
    function test_existing_archive(data) {
        const name = prepare(data.suffix, false);
        const beside = data.mode === "replace-without-trash";
        if (beside)
            TestFiles.archiveTrash("");
        const old = bytes(name), sourceBefore = SettingsProof.projectFolderBytes(source);
        // Compare with a separately saved complete copy of the input project. The
        // old archive is authored from a different fixture and cannot satisfy it.
        const reference = SettingsProof.emptyDirectory();
        const expected = Session.projectDirectoryUrl(SettingsProof.localPath(reference) + "/incoming");
        verify(Session.saveProjectAs(expected, false, true), "A fresh folder copy records the complete incoming project");
        const picker = choose(data.suffix, data.mode === "decline" ? "occupied" : name);
        const confirm = newNameQuestion();
        compare(bytes(name), old, "The file is untouched before the one replacement answer");
        if (data.mode === "decline") {
            press(button(confirm, /^(No|Cancel)$/i), "The replacement question offers a negative answer");
            tryVerify(() => !decision(), 3000, "No closes the replacement question");
            if (picker.visible)
                picker.close();
            compare(bytes(name), old, "No after suffix completion leaves the old archive byte for byte");
            compare(refused.count, 0, "No cancels the replacement without a second question or error");
            allLeft(name);
            return;
        }

        let changed = false;
        const project = Session.project;
        const otherWriter = () => {
            if (project.saving && !changed)
                changed = SettingsProof.write(root, name, "Another program replaced the destination after the answer");
        };
        if (data.mode === "changed")
            project.savingChanged.connect(otherWriter);
        try {
            press(button(confirm, /^(Yes|Replace|Overwrite)$/i), "The replacement question offers an affirmative answer");
            tryVerify(() => !picker.visible && !decision() && !Session.saveGoesOn(),
                      5000, "The answered Save As reaches a settled outcome");
        } finally {
            if (data.mode === "changed")
                project.savingChanged.disconnect(otherWriter);
        }
        compare(SettingsProof.projectFolderBytes(source), sourceBefore,
                "Save As never writes into the incoming project's previous location");
        if (data.mode === "changed") {
            allLeft(name);
            compare(entries(trash), [], "A refused replacement does not discard any archive");
            verify(changed, "The outside writer reached the save hold after confirmation");
            compare(SettingsProof.fileObservation(root, name).text,
                    "Another program replaced the destination after the answer",
                    "An approval for an earlier file cannot overwrite the new destination bytes");
            compare(finished.count, 1, "The changed destination has one settled Save As outcome");
            compare(finished.signalArguments[0][0], false, "The changed destination is refused");
            verify(Session.lastError !== "" && project.modified,
                   "The app explains the refusal and the edit remains unsaved");
            return;
        }
        compare(Session.lastError, "", "A confirmed existing regular archive saves without a refusal");
        compare(finished.count, 1, "The single confirmation leads to exactly one Save As outcome");
        compare(finished.signalArguments[0][0], true, "The save reports the verified publication as successful");
        const written = bytes(name);
        verify(written !== old, "A confirmed save actually changes the file at the chosen path");
        verify(written.startsWith(data.suffix === "h5" ? "iUhERg0KGgo" : "UEsD"),
               "The new file has the independently recognised signature of the chosen archive format");
        const preserved = preservedFile(name, old, beside);
        if (beside)
            tryVerify(() => notices.signalArguments.some(args => args[0].includes("could not go to the trash") &&
                                                                args[0].includes(preserved)), 3000,
                      "The save notice names the intact sibling of the new archive");
        verifyReopens(name, expected);
    }
    function test_destination_changes_while_question_is_open_data() {
        const rows = [];
        for (const suffix of ["zip", "h5"])
            for (const replace of [false, true])
                rows.push({tag: suffix + (replace ? "-replaced" : "-removed"), suffix, replace});
        return rows;
    }
    function test_destination_changes_while_question_is_open(data) {
        const name = prepare(data.suffix, false);
        const before = bytes(name), sourceBefore = SettingsProof.projectFolderBytes(source);
        const picker = choose(data.suffix, "occupied");
        const confirm = newNameQuestion();
        compare(confirm.objectName, "saveAs.replace", "The native chooser has handed the final replacement question to edi");
        compare(bytes(name), before, "The archive in the open question still has its original bytes");
        verify(SettingsProof.remove(root, name), "The independent writer removes the file named in the question");
        const newer = "The new file from a different program";
        if (data.replace)
            verify(SettingsProof.write(root, name, newer), "The independent writer leaves a different file under the same name");
        const observed = SettingsProof.fileObservation(root, name);
        compare(observed.exists, data.replace, "The file change precedes the confirmation answer");
        press(button(confirm, /^(Yes|Replace|Overwrite)$/i), "The person answers the still-open original question");
        settled(picker);
        compare(finished.count, 1, "The outdated answer reaches one outcome");
        compare(finished.signalArguments[0][0], false, "The outdated answer cannot commit a save");
        const after = SettingsProof.fileObservation(root, name);
        compare(after.exists, data.replace, "A removed destination is never recreated by its old confirmation");
        if (data.replace)
            compare(after.text, newer, "The different file survives the old confirmation byte for byte");
        compare(SettingsProof.projectFolderBytes(source), sourceBefore, "Refusal leaves the open project's saved bytes intact");
        verify(Session.project.modified && Session.lastError !== "", "The user is told the save failed and can retry the same edit");
        allLeft(...(data.replace ? [name] : []));
    }

    function test_late_answer_after_second_save_as() {
        const firstName = prepare("zip", false);
        const before = bytes(firstName), sourceBefore = SettingsProof.projectFolderBytes(source);
        choose("zip", "occupied");
        const firstQuestion = newNameQuestion();
        compare(firstQuestion.objectName, "saveAs.replace", "The first request is waiting for edi's own replacement answer");
        const secondPicker = openPicker("zip", true);
        tryVerify(() => !firstQuestion.visible, 3000, "Starting Save a copy retires the first move confirmation");
        const secondName = "second.zip";
        finished.clear();
        firstQuestion.accept();
        verify(secondPicker.visible, "Answering the retired question leaves the second chooser open");
        compare(finished.count, 0, "The retired answer cannot finish the second Save As");
        compare(bytes(firstName), before, "The retired move leaves its original destination byte for byte");
        verify(!SettingsProof.fileObservation(root, secondName).exists, "The second destination has not been chosen yet");
        submitName(secondName);
        settled(secondPicker);
        compare(finished.count, 1, "Only the second Save As reaches an outcome after the stale answer");
        compare(finished.signalArguments[0][0], true, "The second Save a copy publishes its own destination");
        verify(SettingsProof.sameExistingPath(Session.projectLocation, SettingsProof.localPath(source)), "The second request keeps its copy mode and the open project");
        compare(SettingsProof.projectFolderBytes(source), sourceBefore, "The copy leaves the current project's saved bytes intact");
        compare(bytes(firstName), before, "The second save does not touch the first request's destination");
        allLeft(firstName, secondName);
        Session.closeProject();
        verify(Session.openProject(location(secondName)), "The second copy opens normally");
        compare(Session.project.description, description, "Only the chosen second copy contains the pending edit");
    }

    function test_tutorial_cannot_replace_data() {
        return [{tag: "zip", suffix: "zip"}, {tag: "h5", suffix: "h5"}];
    }
    function test_tutorial_cannot_replace(data) {
        const name = prepare(data.suffix, false);
        const old = bytes(name);
        const tutorial = findChild(app, "tutorialPanel");
        verify(tutorial !== null, "The live window exposes its actual Tutorial action owner");
        tutorial.projectSaveFolder = String(root);
        tutorial.perform("saved-as:" + name);
        verify(/already exists/i.test(Session.lastError), "A scripted save reports the occupied file");
        verify(!decision() && Session.project.modified, "A tutorial cannot imply a human replacement answer");
        compare(bytes(name), old, "A tutorial's unconfirmed save preserves the existing archive");
        allLeft(name);
    }

    function test_own_archive_data() {
        const rows = [];
        for (const suffix of ["zip", "h5"])
            for (const external of [false, true])
                rows.push({tag: suffix + (external ? "-outside-edit" : "-unchanged"), suffix, external});
        return rows;
    }
    function test_own_archive(data) {
        const external = data.external ? externalArchive(data.suffix) : null;
        const name = prepare(data.suffix, true);
        if (data.external)
            verify(TestFiles.replaceArchive(external, location(name)),
                   "A separate writer installs a different complete project after the archive was opened");
        const before = bytes(name);
        choose(data.suffix, name);
        tryVerify(() => decision() || outsideQuestion.count || refused.count ||
                  finished.count > 0 || Session.lastError !== "" ||
                  SettingsProof.fileObservation(root, name).base64 !== before, 4000,
                  "The Save As of the current place reaches its actual Save outcome");
        // Some native pickers ask before returning the pathname. That answer must
        // never stand in for Save's check of the archive the project opened.
        if (outsideQuestion.count === 0 && decision(true))
            press(button(decision(true), /^(Yes|Replace|Overwrite)$/i), "Approve the native chooser's same-name question");
        if (data.external) {
            tryCompare(outsideQuestion, "count", 1, 3000, "Save As at the current place checks for outside changes as Save does");
            compare(bytes(name), before, "The outside edit remains while Save asks for its own answer");
            Session.answerSaveOverwrite(outsideQuestion.signalArguments[0][0], false);
            tryVerify(() => !Session.saveGoesOn(), 3000, "Cancelling the outside-change question settles the save");
            compare(bytes(name), before, "The negative outside-change answer preserves the archive byte for byte");
            verify(Session.project.modified, "The unsaved edit survives declining the outside-change question");
        } else {
            tryVerify(() => SettingsProof.fileObservation(root, name).base64 !== before && !Session.saveGoesOn(),
                      4000, "Saving at the current unchanged archive writes the pending edit");
            compare(outsideQuestion.count, 0, "An unchanged own archive does not raise an outside-change question");
            Session.closeProject();
            verify(Session.openProject(location(name)), "The current archive reopens after Save");
            compare(Session.project.description, description, "The ordinary Save writes this edit into the current archive");
        }
        allLeft(name);
        compare(entries(trash), [], "No archive goes to the trash without an outside-change replacement");
    }

    function externalArchive(suffix) {
        const path = Session.projectDirectoryUrl(SettingsProof.localPath(SettingsProof.emptyDirectory()) +
                                                 "/external." + suffix);
        tryVerify(() => Session.project.readyForEdit(), 5000,
                  "The independent project is ready before the outside archive is written");
        verify(Session.saveProjectAs(path, true, true), "The outside writer has a complete independent project archive");
        return path;
    }
    function test_own_archive_replace_data() {
        const rows = [];
        for (const suffix of ["zip", "h5"])
            for (const saveAs of [false, true])
                for (const beside of [false, true])
                    rows.push({tag: [suffix, saveAs ? "save-as" : "save", beside ? "beside" : "trash"].join("-"),
                               suffix, saveAs, beside});
        return rows;
    }
    function test_own_archive_replace(data) {
        const external = externalArchive(data.suffix);
        const name = prepare(data.suffix, true);
        const opened = bytes(name);
        if (data.beside)
            TestFiles.archiveTrash("");
        verify(TestFiles.replaceArchive(external, location(name)), "An outside writer replaces the open archive with a complete file");
        const outside = bytes(name);
        verify(outside !== opened, "The archive on disk differs from the original one the app opened");
        if (data.saveAs) {
            choose(data.suffix, name);
            tryVerify(() => outsideQuestion.count || decision(true), 4000,
                      "The chooser returns the current archive to the outside-change check");
            if (!outsideQuestion.count && decision(true))
                press(button(decision(true), /^(Yes|Replace|Overwrite)$/i), "The chooser forwards the current archive name");
        } else {
            press(findChild(app, "appBar.button.save"), "The ordinary Save button accepts a pointer press");
        }
        tryCompare(outsideQuestion, "count", 1, 4000, "The current archive asks once about the outside change");
        compare(bytes(name), outside, "The outside file is whole before the actual Overwrite answer");
        press(findChild(app, "save.overwrite.overwrite"), "The visible outside-change question accepts Overwrite");
        tryVerify(() => !Session.saveGoesOn() && !Session.project.modified, 5000,
                  "The confirmed save settles and clears the pending edit");
        const preserved = preservedFile(name, outside, data.beside);
        if (data.beside)
            tryVerify(() => notices.signalArguments.some(args => args[0].includes("could not go to the trash") &&
                                                                args[0].includes(preserved)), 3000,
                      "The outside-change save tells the user exactly where its earlier file remains");
        Session.closeProject();
        verify(Session.openProject(location(name)), "The current archive reopens after its confirmed Save");
        compare(Session.project.description, description, "The reopened archive contains the edit the user chose to save");
    }
}
