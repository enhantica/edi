// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0

TestCase {
    id: test
    name: "EditHistory"
    when: windowShown
    required property url mailbox
    property var inputs
    property var window
    Component { id: application; Main {} }

    function initTestCase() {
        const input = SettingsProof.fileObservation(mailbox, "input.json");
        verify(input.exists, "The history case must have its independently prepared project inputs");
        inputs = JSON.parse(input.text);
        Preferences.engineThreads = 1;
        window = application.createObject(null, {visible: true, width: 1400, height: 900});
        verify(window !== null, "History actions are visible in the production window");
        window.requestActivate();
    }

    function cleanupTestCase() {
        Session.closeProject();
        window.quitting = true;
        window.visible = false;
        window.destroy();
    }

    function open(location) {
        verify(Session.openProject(location), "The prepared project opens: " + Session.lastError);
        tryVerify(() => Session.project !== null && Session.project.readyForEdit(), 12000,
                  "The opened project settles before an edit is applied");
        return Session.project;
    }

    function button(action) {
        const objects = Probe.objectsNamed(window, "appBar.button." + action);
        compare(objects.length, 1, "The app bar has one " + action + " action");
        return objects[0];
    }

    function perform(action) {
        const control = button(action);
        tryCompare(control, "enabled", true, 5000, "The " + action + " action must be available");
        control.clicked();
        tryVerify(() => Session.project.readyForEdit(), 10000,
                  "The " + action + " operation finishes before the next action");
    }

    function save() {
        Session.setNextSaveData("linked");
        // A save asked for while an edit is still being calculated is written when that ends (ADR-0149).
        verify(Session.save() || Session.lastError === "", "Save writes the current project: " + Session.lastError);
        tryCompare(Session.project, "modified", false, 15000, "The published revision is marked saved");
        tryVerify(() => Session.project.readyForEdit(), 12000, "The save ends before the next edit");
    }

    function saveAs(location) {
        Session.setNextSaveData("linked");
        verify(Session.saveProjectAs(location, false, false) || Session.lastError === "",
               "Save As publishes a complete project: " + Session.lastError);
        tryCompare(Session.project, "modified", false, 15000, "Save As marks the published revision saved");
        tryVerify(() => Session.project.readyForEdit(), 12000, "Save As ends before the next edit");
    }

    function test_revision_model() {
        const project = open(inputs.source);
        project.title = inputs.startTitle;
        save();
        // Reopening makes the independent initial state the bottom of both stacks.
        Session.closeProject();
        const live = open(inputs.source);
        for (const step of inputs.operations) {
            switch (step.operation) {
            case "edit":
                live.title = step.title;
                tryVerify(() => live.readyForEdit(), 12000, "The title edit ends before the next action");
                break;
            case "save":
                save();
                break;
            case "undo":
            case "redo":
                if (button(step.operation).enabled)
                    perform(step.operation);
                break;
            }
            compare(live.title, step.title, "History reaches the expected title after " + step.operation);
            compare(live.modified, step.modified, "The modified mark follows the saved revision after " + step.operation);
            compare(button("undo").enabled, step.undo, "Undo availability follows the retained steps");
            compare(button("redo").enabled, step.redo, "Redo availability follows the retained steps");
        }
    }

    function editedValue(project) {
        if (inputs.kind === "title") return project.title;
        if (inputs.kind === "atom") return Probe.rows(project.currentStructure.atomSites)[2].adpIso.value;
        return project.currentStructure.cell.lengthA.value;
    }

    function edit(project, value) {
        if (inputs.kind === "title") project.title = value;
        else if (inputs.kind === "atom") Probe.rows(project.currentStructure.atomSites)[2].adpIso.value = value;
        else project.currentStructure.cell.lengthA.value = value;
        tryVerify(() => project.readyForEdit(), 12000, "Each edit ends before the next action");
        compare(editedValue(project), value, "The project takes the edited value");
    }

    function test_edit_after_redo_is_saved() {
        const project = open(inputs.source);
        if (inputs.kind === "fitted") {
            tryCompare(project.fit, "available", true, 10000, "The measured project can be fitted");
            project.fit.start();
            tryVerify(() => !project.fit.running && project.fit.outcome !== "", 20000, "The fit ends");
            verify(project.fit.outcome !== "failed", "The fit gives a result to edit");
            tryVerify(() => project.readyForEdit(), 12000, "The fit's result settles before it is edited");
        }
        edit(project, inputs.values[0]);
        edit(project, inputs.values[1]);
        save();
        perform("undo");
        compare(editedValue(project), inputs.values[0], "Undo after a save returns the earlier value");
        perform("redo");
        compare(editedValue(project), inputs.values[1], "Redo returns the saved value");
        edit(project, inputs.values[2]);
        save();
        compare(editedValue(project), inputs.values[2], "A save keeps the last edit in the open project");
        Session.closeProject();
        compare(editedValue(open(inputs.source)), inputs.values[2], "The reopened project has the last edit");
    }

    function test_refused_text_leaves_a_redo_branch() {
        const project = open(inputs.source);
        // The Text tab shows the names the program writes today, not those of an older file.
        saveAs(inputs.current);
        project.title = "Undo branch witness";
        tryVerify(() => project.readyForEdit(), 12000, "The title edit ends before it is undone");
        perform("undo");
        const before = project.title;
        const modified = project.modified;
        compare(button("redo").enabled, true, "Undo creates a real redo branch before refusal");
        const file = "experiments/hrpt.edi";
        const text = SettingsProof.fileObservation(inputs.current, file).text;
        const error = project.applyText(file, text + "\n_history_bad_category.value 17\n");
        verify(error.includes("history_bad_category"), "Text edit refuses the invalid category by name: " + error);
        compare(project.title, before, "Refusal preserves the live project");
        compare(project.modified, modified, "Refusal preserves the saved revision relation");
        compare(button("undo").enabled, false, "Refusal cannot add an Undo step");
        compare(SettingsProof.fileObservation(inputs.current, file).text, text,
                "Refusal leaves the saved experiment unchanged");
        perform("redo");
        compare(project.title, "Undo branch witness", "Refusal leaves the original Redo step reachable");
    }

    function test_excluded_region_position() {
        const project = open(inputs.source);
        function ids() {
            const regions = project.currentExperiment.excludedRegions;
            return Array.from({length: regions.count}, (_, index) => String(regions.text(index, "id")));
        }
        compare(ids(), ["1", "2", "3"], "The three independently authored region ids have a fixed order");
        project.currentExperiment.excludedRegions.remove(1);
        tryVerify(() => project.readyForEdit(), 10000, "Removing the middle row settles before Undo");
        compare(ids(), ["1", "3"], "The middle region alone was removed");
        perform("undo");
        compare(ids(), ["1", "2", "3"], "Undo restores the removed region in its original position");
        perform("redo");
        compare(ids(), ["1", "3"], "Redo removes the same middle region again");
    }

    function test_wavelength_roundtrip() {
        const project = open(inputs.source);
        saveAs(inputs.before);
        const file = "experiments/hrpt.edi";
        const text = SettingsProof.fileObservation(inputs.before, file).text;
        const wavelength = /^_instrument\.setup_wavelength\s+1\.494\s*$/m;
        verify(wavelength.test(text), "The starting wavelength is the committed nontrivial value");
        compare(project.applyText(file, text.replace(wavelength, "_instrument.setup_wavelength 1.5")),
                "", "The real Text edit accepts the authored wavelength");
        tryVerify(() => project.readyForEdit(), 10000, "The changed wavelength finishes calculating");
        saveAs(inputs.after);
        perform("undo");
        saveAs(inputs.undone);
        perform("redo");
        saveAs(inputs.redone);
        perform("undo");
        saveAs(inputs.undoneAgain);
    }

    function test_keyboard_focus() {
        const project = open(inputs.source);
        project.title = "Keyboard history";
        tryCompare(button("undo"), "enabled", true, 5000, "A saved field edit can be undone");
        const edit = Qt.createQmlObject('import QtQuick; TextInput { width: 120; height: 40; z: 999 }',
                                        window.contentItem, "historyTextEditor");
        edit.forceActiveFocus();
        tryVerify(() => edit.activeFocus, 5000, "The text editor has real keyboard focus");
        keyClick(Qt.Key_D);
        compare(edit.text, "d", "The text editor receives a local value before Undo");
        keyClick(Qt.Key_Z, Qt.ControlModifier);
        compare(edit.text, "", "Undo in a text field stays in the text editor");
        compare(project.title, "Keyboard history", "Local text Undo does not alter project history");
        window.contentItem.forceActiveFocus();
        keyClick(Qt.Key_Z, Qt.ControlModifier);
        compare(project.title, inputs.startTitle, "Undo outside text fields restores the project edit");
        keyClick(Qt.Key_Z, Qt.ControlModifier | Qt.ShiftModifier);
        compare(project.title, "Keyboard history", "Redo outside text fields restores the applied edit");
        edit.destroy();
    }

    function test_migrate_archive() {
        const project = open(inputs.source);
        compare(project.currentExperiment.name, inputs.experiment, "The archived experiment retains its identity");
        Session.setNextSaveData("linked");
        verify(Session.saveProjectAs(inputs.destination, true, false),
               "Save As publishes a migrated archive: " + Session.lastError);
        Session.closeProject();
        const reopened = open(inputs.destination);
        compare(reopened.currentExperiment.name, inputs.experiment,
                "The migrated archive can reopen with its experimental identity");
        verify(!reopened.modified, "Opening the migrated archive starts at its saved revision");
        verify(reopened.canUndo, "The saved start-parameter record reconstructs one fit step");
    }

    function test_fit_redo() {
        const project = open(inputs.source);
        const cell = () => project.currentStructure.cell.lengthA.value;
        const fit = project.fit;
        compare(cell(), inputs.before, "The fit starts at the committed cell length");
        tryCompare(fit, "available", true, 10000, "The measured fixture admits Auto fit");
        fit.start();
        tryVerify(() => !fit.running && fit.outcome !== "", 20000,
                  "Auto fit commits its accepted record");
        verify(fit.outcome !== "failed", "Auto fit succeeds on the committed measured input");
        const fitted = cell();
        const outcome = fit.outcome;
        const status = fit.status;
        verify(Math.abs(fitted - inputs.after) <= inputs.tolerance,
               "The fitted cell agrees with the release CLI at saved precision");
        perform("undo");
        compare(cell(), inputs.before, "Undo restores the exact pre-fit cell");
        compare(fit.outcome, "", "Undo clears the fit record when the starting project had none");
        compare(fit.status, "", "Undo removes the accepted fit status");
        let starts = 0;
        const count = () => { if (fit.running) ++starts; };
        fit.runningChanged.connect(count);
        try {
            perform("redo");
            compare(cell(), fitted, "Redo restores the accepted fit value exactly");
            compare(fit.outcome, outcome, "Redo restores the accepted fit record");
            compare(fit.status, status, "Redo restores the status of the accepted fit");
            compare(starts, 0, "Redo restores a fit without starting another one");
        } finally {
            fit.runningChanged.disconnect(count);
        }

        save();
        Session.closeProject();
        const reopened = open(inputs.source);
        verify(Math.abs(reopened.currentStructure.cell.lengthA.value - fitted) <= inputs.tolerance,
               "Reopening reads the accepted cell at saved precision");
        compare(reopened.fit.outcome, outcome, "Reopen reads the saved fit record");
        perform("undo");
        compare(reopened.currentStructure.cell.lengthA.value, inputs.before,
                "The reopened project's one Undo restores the recorded start value");
        compare(reopened.fit.outcome, "", "Undo after reopen clears the fit record");
        compare(button("undo").enabled, false, "Reopen restored exactly one fit step");
        perform("redo");
        compare(reopened.fit.outcome, outcome, "Redo after reopen returns to the saved fit record");
    }

    function getCalibrationText() {
        const text = SettingsProof.fileObservation(inputs.source, "experiments/sample.edi").text;
        const angle = /^_instrument\.setup_monochromator_twotheta[^\n]*\n/m;
        verify(angle.test(text), "The committed X-ray input declares its calibrated angle");
        return {text, angle};
    }

    function test_calibrated_angle_deletion() {
        const project = open(inputs.source);
        const file = "experiments/sample.edi";
        const calibration = getCalibrationText();
        const omitted = calibration.text.replace(calibration.angle, "");
        const refusal = project.applyText(file, omitted);
        verify(refusal.includes("monochromator"), "Removing a listed term is refused with its name");
        compare(project.modified, false, "Refusing a calibrated-term deletion leaves the saved revision current");
        compare(project.canUndo, false, "The refused deletion adds no Undo step");
        saveAs(inputs.repaired);
    }

    function test_calibrated_angle_zero() {
        const project = open(inputs.source);
        const file = "experiments/sample.edi";
        const calibration = getCalibrationText();
        compare(project.applyText(file, calibration.text.replace(calibration.angle,
                "_instrument.setup_monochromator_twotheta 0\n")), "",
                "An explicit calibrated angle of zero is accepted");
        tryVerify(() => project.readyForEdit(), 10000, "The zero-valued calibration finishes calculating");
        saveAs(inputs.zero);
        Session.closeProject();
        open(inputs.zero);
        saveAs(inputs.reopened);
    }

    function test_calibrated_angle_legacy() {
        open(inputs.source);
        tryVerify(() => Probe.rows(Session.loadWarnings).some(row =>
                      /monochromator/i.test(String(row.message))), 5000,
                  "Opening a legacy project with an absent listed angle explains the repair");
        saveAs(inputs.repaired);
    }

    function test_new_report_survives_undo() {
        const project = open(inputs.source);
        const file = "reports/report.edi";
        const text = SettingsProof.fileObservation(inputs.source, file).text;
        compare(project.applyText(file, text.replace("_report.html_offline true", "_report.html_offline false")),
                "", "The report option changes through Text edit");
        const report = project.report;
        report.prepareSave();
        report.saveReport("sans-serif");
        tryVerify(() => report.savedReports.length === 1, 10000,
                  "Save report publishes a new row after the Text edit");
        const row = report.savedReports[0];
        const facts = SettingsProof.fileFacts(inputs.source, "reports/" + row.name);
        verify(facts.bytes > 0, "The reported row has a published HTML file");
        perform("undo");
        compare(report.savedReports.length, 1, "Undo leaves the report saved after the Text edit in the list");
        compare(report.savedReports[0].name, row.name, "The newer report retains its identity");
        compare(SettingsProof.fileFacts(inputs.source, "reports/" + row.name), facts,
                "Undo leaves the newer report file unchanged");
        save();
    }
}
